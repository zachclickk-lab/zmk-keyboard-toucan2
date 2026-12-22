/*
 * Procedural 1-bit display modes for Toucan 2's 144x168 Sharp MIP central display:
 *   1. seismograph  - Scrolling 1-bit paper-drum keystroke recorder (12 Hz active, auto-pause)
 *   2. odometer_wpm - 6-digit rolling session odometer + live WPM & 60s sparkline
 *   3. falling_sand    - Fixed Light-mode 48x56 (3x3 px grain) sand pile + wind-gust clear
 *   4. heatmap_36      - Stacked split 36-key schematic with live flash & 5-level Bayer dither
 *   5. cave_formations - 7-column karst grotto: stalactites, drips, rubble-founded stalagmites,
 *                        3-fall collapse wipe, vaulted Bayer cave BG, and 50-key swooping bat
 *
 * Zero extra framebuffer RAM: reuses the single shared 144x168 1-bit canvas buffer
 * owned by widgets/keylog_canvas.c (~3,032 B). All timers run on zmk_display_work_q(),
 * cap at <=15 Hz, and auto-stop when idle or when the Mouse layer (Layer 4) is active.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include <dt-bindings/zmk/hid_usage.h>
#include <dt-bindings/zmk/hid_usage_pages.h>
#include <zmk/ble.h>
#include <zmk/display.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/keymap.h>

#include "keylog_canvas.h"
#include "procedural.h"
#include "util.h"

#ifdef SCREEN_HAS_PROCEDURAL

#define PROC_W SCREEN_WIDTH
#define PROC_H SCREEN_HEIGHT

/* Active timer cadences (<= 15 Hz max, only running during active motion) */
#define SEISMO_TICK_MS       83U   /* ~12 Hz */
#define SEISMO_IDLE_TICKS    26U   /* ~2.2s flat before auto-pause */
#define ODO_ROLL_TICK_MS     66U   /* ~15 Hz for 3-frame mechanical drum roll */
#define WPM_BUCKET_TICK_MS   1000U /* 1 Hz sparkline bucket shift while active */
#define SAND_TICK_MS         71U   /* ~14 Hz */
#define CAVE_TICK_MS         71U   /* ~14 Hz (only active during drips, bat, or break-off) */
#define DOUBLE_TAP_RESET_MS  450LL /* Double-tap &toggle_theme window for session reset */

/* ---------------------------------------------------------------------------
 * Compact 3x5 bitmap font (used at 2x = 6x10 px for bold headers/badges)
 * --------------------------------------------------------------------------- */
#if defined(SCREEN_ENABLE_FALLING_SAND) || defined(SCREEN_ENABLE_HEATMAP_36)
#define PG3X5(r0, r1, r2, r3, r4)                                                                  \
    ((uint16_t)((((uint16_t)(r0) & 7U) << 12) | (((uint16_t)(r1) & 7U) << 9) |                     \
                (((uint16_t)(r2) & 7U) << 6) | (((uint16_t)(r3) & 7U) << 3) |                      \
                ((uint16_t)(r4) & 7U)))

static const uint16_t proc_font_3x5[64] = {
    PG3X5(0, 0, 0, 0, 0), PG3X5(2, 2, 2, 0, 2), PG3X5(5, 5, 0, 0, 0), PG3X5(5, 7, 5, 7, 5),
    PG3X5(3, 6, 2, 3, 6), PG3X5(5, 1, 2, 4, 5), PG3X5(2, 5, 2, 5, 3), PG3X5(2, 2, 0, 0, 0),
    PG3X5(1, 2, 2, 2, 1), PG3X5(4, 2, 2, 2, 4), PG3X5(0, 5, 2, 5, 0), PG3X5(0, 2, 7, 2, 0),
    PG3X5(0, 0, 0, 2, 4), PG3X5(0, 0, 7, 0, 0), PG3X5(0, 0, 0, 0, 2), PG3X5(1, 1, 2, 4, 4),
    PG3X5(7, 5, 5, 5, 7), PG3X5(2, 6, 2, 2, 7), PG3X5(7, 1, 7, 4, 7), PG3X5(7, 1, 3, 1, 7),
    PG3X5(5, 5, 7, 1, 1), PG3X5(7, 4, 7, 1, 7), PG3X5(7, 4, 7, 5, 7), PG3X5(7, 1, 2, 2, 2),
    PG3X5(7, 5, 7, 5, 7), PG3X5(7, 5, 7, 1, 7), PG3X5(0, 2, 0, 2, 0), PG3X5(0, 2, 0, 2, 4),
    PG3X5(1, 2, 4, 2, 1), PG3X5(0, 7, 0, 7, 0), PG3X5(4, 2, 1, 2, 4), PG3X5(7, 1, 3, 0, 2),
    PG3X5(7, 5, 7, 4, 7), PG3X5(2, 5, 7, 5, 5), PG3X5(6, 5, 6, 5, 6), PG3X5(3, 4, 4, 4, 3),
    PG3X5(6, 5, 5, 5, 6), PG3X5(7, 4, 6, 4, 7), PG3X5(7, 4, 6, 4, 4), PG3X5(3, 4, 5, 5, 3),
    PG3X5(5, 5, 7, 5, 5), PG3X5(7, 2, 2, 2, 7), PG3X5(1, 1, 1, 5, 7), PG3X5(5, 5, 6, 5, 5),
    PG3X5(4, 4, 4, 4, 7), PG3X5(5, 7, 7, 5, 5), PG3X5(5, 7, 7, 7, 5), PG3X5(7, 5, 5, 5, 7),
    PG3X5(6, 5, 6, 4, 4), PG3X5(7, 5, 5, 7, 1), PG3X5(6, 5, 6, 5, 5), PG3X5(3, 4, 2, 1, 6),
    PG3X5(7, 2, 2, 2, 2), PG3X5(5, 5, 5, 5, 7), PG3X5(5, 5, 5, 5, 2), PG3X5(5, 5, 7, 7, 5),
    PG3X5(5, 5, 2, 5, 5), PG3X5(5, 5, 2, 2, 2), PG3X5(7, 1, 2, 4, 7), PG3X5(3, 2, 2, 2, 3),
    PG3X5(4, 4, 2, 1, 1), PG3X5(6, 2, 2, 2, 6), PG3X5(2, 5, 0, 0, 0), PG3X5(0, 0, 0, 0, 7),
};
#endif

/* ---------------------------------------------------------------------------
 * Crisp 5x7 bitmap font (5px wide x 7px tall, 6px advance) for high MIP legibility
 * --------------------------------------------------------------------------- */
#if defined(SCREEN_ENABLE_SEISMOGRAPH) || defined(SCREEN_ENABLE_ODOMETER_WPM) ||                   \
    defined(SCREEN_ENABLE_HEATMAP_36) || defined(SCREEN_ENABLE_CAVE_FORMATIONS)
static const uint8_t proc_font_5x7_digits[10][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, /* 0 */
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* 1 */
    {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F}, /* 2 */
    {0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E}, /* 3 */
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, /* 4 */
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, /* 5 */
    {0x0E, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x0E}, /* 6 */
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, /* 7 */
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, /* 8 */
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}, /* 9 */
};

static const uint8_t proc_font_5x7_upper[26][7] = {
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* A */
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, /* B */
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, /* C */
    {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}, /* D */
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, /* E */
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, /* F */
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, /* G */
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, /* H */
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, /* I */
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, /* J */
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, /* K */
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, /* L */
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, /* M */
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, /* N */
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* O */
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, /* P */
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, /* Q */
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, /* R */
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, /* S */
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, /* T */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, /* U */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, /* V */
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}, /* W */
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, /* X */
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, /* Y */
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, /* Z */
};

static const uint8_t *lookup_5x7(char c) {
    static const uint8_t sym_pct[7] = {0x19, 0x19, 0x02, 0x04, 0x08, 0x13, 0x13};
    static const uint8_t sym_plus[7] = {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00};
    static const uint8_t sym_minus[7] = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
    static const uint8_t sym_colon[7] = {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00};

    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    if (c >= '0' && c <= '9') {
        return proc_font_5x7_digits[c - '0'];
    }
    if (c >= 'A' && c <= 'Z') {
        return proc_font_5x7_upper[c - 'A'];
    }
    switch (c) {
    case '%':
        return sym_pct;
    case '+':
        return sym_plus;
    case '-':
        return sym_minus;
    case ':':
        return sym_colon;
    default:
        return NULL;
    }
}

static void draw_text_5x7(const char *str, int16_t x, int16_t y, bool on) {
    int16_t cx = x;
    while (*str != '\0') {
        const uint8_t *rows = lookup_5x7(*str++);
        if (rows != NULL) {
            for (int16_t r = 0; r < 7; r++) {
                uint8_t bits = rows[r];
                for (int16_t c = 0; c < 5; c++) {
                    if (bits & (0x10U >> c)) {
                        keylog_canvas_draw_pixel((int16_t)(cx + c), (int16_t)(y + r), on);
                    }
                }
            }
        }
        cx = (int16_t)(cx + 6);
    }
}
#endif

#ifdef SCREEN_ENABLE_ODOMETER_WPM
static const uint8_t proc_digits_6x9[10][9] = {
    {0x1E, 0x33, 0x33, 0x37, 0x3B, 0x33, 0x33, 0x33, 0x1E}, /* 0 */
    {0x0C, 0x1C, 0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3F}, /* 1 */
    {0x1E, 0x33, 0x03, 0x06, 0x0C, 0x18, 0x30, 0x33, 0x3F}, /* 2 */
    {0x1E, 0x33, 0x03, 0x03, 0x1E, 0x03, 0x03, 0x33, 0x1E}, /* 3 */
    {0x06, 0x0E, 0x1E, 0x36, 0x36, 0x3F, 0x06, 0x06, 0x06}, /* 4 */
    {0x3F, 0x30, 0x30, 0x3E, 0x03, 0x03, 0x03, 0x33, 0x1E}, /* 5 */
    {0x1E, 0x33, 0x30, 0x3E, 0x33, 0x33, 0x33, 0x33, 0x1E}, /* 6 */
    {0x3F, 0x33, 0x03, 0x06, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C}, /* 7 */
    {0x1E, 0x33, 0x33, 0x33, 0x1E, 0x33, 0x33, 0x33, 0x1E}, /* 8 */
    {0x1E, 0x33, 0x33, 0x33, 0x1F, 0x03, 0x03, 0x33, 0x1E}, /* 9 */
};
#endif /* SCREEN_ENABLE_ODOMETER_WPM */

#if defined(SCREEN_ENABLE_SEISMOGRAPH) || defined(SCREEN_ENABLE_ODOMETER_WPM) ||                   \
    defined(SCREEN_ENABLE_HEATMAP_36) || defined(SCREEN_ENABLE_CAVE_FORMATIONS)
/* Full layer names matching config/toucan.keymap */
static const char *const layer_full_names[5] = {
    "MAIN", "LOWER", "RAISE", "ADJUST", "MOUSE",
};

static const char *get_layer_full_name(uint8_t idx) {
    return (idx < ARRAY_SIZE(layer_full_names)) ? layer_full_names[idx] : "MAIN";
}
#endif

/*
 * Map Toucan 2 physical 42-key position (0..41) -> 36 active key index (0..35),
 * or -1 for disabled outer pinky positions (0, 11, 12, 23, 24, 35).
 */
static int8_t pos42_to_idx36(uint32_t pos) {
    if (pos >= 1U && pos <= 5U) {
        return (int8_t)(pos - 1U);
    }
    if (pos >= 6U && pos <= 10U) {
        return (int8_t)(18U + (pos - 6U));
    }
    if (pos >= 13U && pos <= 17U) {
        return (int8_t)(5U + (pos - 13U));
    }
    if (pos >= 18U && pos <= 22U) {
        return (int8_t)(23U + (pos - 18U));
    }
    if (pos >= 25U && pos <= 29U) {
        return (int8_t)(10U + (pos - 25U));
    }
    if (pos >= 30U && pos <= 34U) {
        return (int8_t)(28U + (pos - 30U));
    }
    if (pos >= 36U && pos <= 38U) {
        return (int8_t)(15U + (pos - 36U));
    }
    if (pos >= 39U && pos <= 41U) {
        return (int8_t)(33U + (pos - 39U));
    }
    return -1;
}

#ifdef SCREEN_ENABLE_FALLING_SAND
/* Map 36-key index (0..35) -> horizontal split column (0..9) */
static const uint8_t idx36_to_col10[36] = {
    0, 1, 2, 3, 4, /* Left row 0 */
    0, 1, 2, 3, 4, /* Left row 1 */
    0, 1, 2, 3, 4, /* Left row 2 */
    2, 3, 4,       /* Left thumbs */
    5, 6, 7, 8, 9, /* Right row 0 */
    5, 6, 7, 8, 9, /* Right row 1 */
    5, 6, 7, 8, 9, /* Right row 2 */
    5, 6, 7,       /* Right thumbs */
};

static const uint8_t col10_to_sand_x[10] = {3, 7, 12, 17, 21, 26, 30, 35, 40, 44};
#endif /* SCREEN_ENABLE_FALLING_SAND */

#ifdef SCREEN_ENABLE_CAVE_FORMATIONS
/*
 * Symmetric 7-column split mapping across Toucan 2's 36 active keys (0..35):
 *   C0: L0+L1 (QW/AS/ZX)  C1: L2 (EDC)  C2: L3 (RFV)  C3: L4+R0 (TGB / YHN)
 *   C4: R1 (UJM)          C5: R2 (IK,)  C6: R3+R4 (OP/L'/./)
 */
static const uint8_t idx36_to_col7[36] = {
    0U, 0U, 1U, 2U, 3U, /* Left row 0 */
    0U, 0U, 1U, 2U, 3U, /* Left row 1 */
    0U, 0U, 1U, 2U, 3U, /* Left row 2 */
    2U, 2U, 3U,         /* Left thumbs */
    3U, 4U, 5U, 6U, 6U, /* Right row 0 */
    3U, 4U, 5U, 6U, 6U, /* Right row 1 */
    3U, 4U, 5U, 6U, 6U, /* Right row 2 */
    3U, 4U, 4U,         /* Right thumbs */
};
#endif /* SCREEN_ENABLE_CAVE_FORMATIONS */

/* ---------------------------------------------------------------------------
 * Shared drawing helpers (exact parity with local_preview/toucan_preview.html)
 * --------------------------------------------------------------------------- */
#if defined(SCREEN_ENABLE_FALLING_SAND) || defined(SCREEN_ENABLE_HEATMAP_36)
static void draw_text_3x5_scaled(const char *str, int16_t x, int16_t y, bool on, uint8_t scale) {
    int16_t cx = x;
    while (*str != '\0') {
        uint8_t ch = (uint8_t)*str++;
        if (ch >= 'a' && ch <= 'z') {
            ch = (uint8_t)(ch - 'a' + 'A');
        }
        if (ch >= 0x20U && ch <= 0x5FU) {
            uint16_t g = proc_font_3x5[ch - 0x20U];
            for (int16_t r = 0; r < 5; r++) {
                uint8_t bits = (uint8_t)((g >> ((4 - r) * 3)) & 7U);
                for (int16_t c = 0; c < 3; c++) {
                    if (bits & (4U >> c)) {
                        keylog_canvas_fill_rect((int16_t)(cx + c * (int16_t)scale),
                                                (int16_t)(y + r * (int16_t)scale), scale, scale,
                                                on);
                    }
                }
            }
        }
        cx = (int16_t)(cx + 4 * (int16_t)scale);
    }
}
#endif

/* Minimal 5-channel Bluetooth indicator (dot_size 4 -> 28x4 px, dot_size 5 -> 33x5 px) */
static void draw_bt_dots(int16_t x, int16_t y, uint8_t active_idx, bool connected,
                         int16_t dot_size) {
    int16_t step = (int16_t)(dot_size + 2);
    for (uint8_t i = 0U; i < 5U; i++) {
        int16_t dx = (int16_t)(x + (int16_t)i * step);
        if (i == active_idx) {
            if (connected) {
                keylog_canvas_fill_rect(dx, y, dot_size, dot_size, true);
            } else {
                keylog_canvas_draw_rect(dx, y, dot_size, dot_size, true);
                keylog_canvas_draw_hline((int16_t)(dx + 1), (int16_t)(y + dot_size + 1),
                                         (int16_t)(dot_size - 2), true);
            }
        } else {
            keylog_canvas_draw_rect(dx, y, dot_size, dot_size, true);
        }
    }
}

#ifdef SCREEN_ENABLE_HEATMAP_36
/* Larger 16x8 1-bit battery badge (14x8 body + 2x4 right nub, 0..10px fill) */
static void draw_battery_badge(int16_t x, int16_t y, uint8_t pct) {
    if (pct > 100U) {
        pct = 100U;
    }
    keylog_canvas_draw_rect(x, y, 14, 8, true);
    keylog_canvas_fill_rect((int16_t)(x + 14), (int16_t)(y + 2), 2, 4, true);
    int16_t fill_w = (int16_t)(((uint16_t)pct * 10U + 50U) / 100U);
    if (fill_w > 0) {
        keylog_canvas_fill_rect((int16_t)(x + 2), (int16_t)(y + 2), fill_w, 4, true);
    }
}
#endif /* SCREEN_ENABLE_HEATMAP_36 */

/* ---------------------------------------------------------------------------
 * Lightweight shared state (protected by proc_mutex, zero heap allocation)
 * --------------------------------------------------------------------------- */
K_MUTEX_DEFINE(proc_mutex);

static lv_obj_t *active_canvas = NULL;
static enum procedural_mode_id active_mode = PROC_MODE_COUNT;
static bool proc_dark_mode = false;
static bool proc_paused = false;

/* Double-tap &toggle_theme tracking for session reset on odometer_wpm / heatmap_36 */
static int64_t last_theme_tap_ms = 0;
static enum procedural_mode_id last_theme_tap_mode = PROC_MODE_COUNT;

/* Cached status snapshot (updated from screen.c on display work queue) */
static uint8_t cached_layer = 0U;
static uint8_t cached_bt_idx = 0U;
static bool cached_bt_conn = false;
static uint8_t cached_bat_l = 0U;
static uint8_t cached_bat_r = 0U;
static bool cached_chg_l = false;

static uint32_t session_keys = 0U;
#ifdef SCREEN_ENABLE_SEISMOGRAPH
static int64_t last_key_ms = 0;
static uint8_t held_mod_count = 0U;
#endif

/* Mode 1: Seismograph state (~290 B RAM) */
#ifdef SCREEN_ENABLE_SEISMOGRAPH
#define SEISMO_W 142U
static int8_t seismo_trace[SEISMO_W];
static uint8_t seismo_layer_tick[SEISMO_W];
static uint8_t seismo_grid_ofs = 0U;
static int16_t seismo_energy = 0;
static int8_t seismo_sign = 1;
static uint8_t seismo_idle_ticks = 0U;
static bool seismo_active = false;
static uint16_t seismo_last_ms = 0U;
#endif

/* Mode 2: Mechanical Odometer + WPM Sparkline state (~344 B RAM) */
#ifdef SCREEN_ENABLE_ODOMETER_WPM
#define ODO_DIGITS       6U
#define WPM_RING_CAP     64U
#define WPM_BUCKETS      60U
static uint32_t odo_session_keys = 0U;
static uint8_t odo_curr[ODO_DIGITS];
static uint8_t odo_prev[ODO_DIGITS];
static uint8_t odo_roll[ODO_DIGITS];
static bool odo_roll_active = false;

static int64_t wpm_key_times[WPM_RING_CAP];
static uint8_t wpm_ring_head = 0U;
static uint8_t wpm_ring_count = 0U;
static uint8_t wpm_buckets[WPM_BUCKETS];
static uint8_t current_wpm = 0U;
static uint8_t peak_wpm = 0U;
static bool wpm_timer_active = false;
#endif

/* Mode 3: Falling Sand Pile state (bit-packed 48x56 => 672 B RAM total) */
#ifdef SCREEN_ENABLE_FALLING_SAND
#define SAND_W        48U
#define SAND_H        56U
#define SAND_ROW_BYTE (SAND_W / 8U) /* 6 bytes/row */
static uint8_t sand_grid[SAND_H * SAND_ROW_BYTE];
static uint8_t sand_next[SAND_H * SAND_ROW_BYTE];
static bool sand_active = false;
static bool sand_scan_flip = false;
static uint8_t sand_wind_frames = 0U;
static uint16_t sand_grain_count = 0U;
static uint8_t sand_max_row = SAND_H;

static inline bool sand_get(const uint8_t *g, uint8_t x, uint8_t y) {
    return (g[(size_t)y * SAND_ROW_BYTE + (x >> 3)] & (uint8_t)(1U << (x & 7U))) != 0U;
}

static inline void sand_set(uint8_t *g, uint8_t x, uint8_t y, bool on) {
    uint8_t *b = &g[(size_t)y * SAND_ROW_BYTE + (x >> 3)];
    uint8_t m = (uint8_t)(1U << (x & 7U));
    if (on) {
        *b |= m;
    } else {
        *b &= (uint8_t)(~m);
    }
}
#endif /* SCREEN_ENABLE_FALLING_SAND */

/* Mode 4: 36-Key Heatmap state (110 B RAM) */
#ifdef SCREEN_ENABLE_HEATMAP_36
static uint16_t heat_counts[36];
static uint8_t heat_down[36];
static uint16_t heat_max_count = 0U;

static const uint8_t bayer_4x4[16] = {
    0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5,
};
#endif

/* Mode 5: Cave Formations state (~350 B static RAM, zero heap allocation) */
#ifdef SCREEN_ENABLE_CAVE_FORMATIONS
#define CAVE_COLS           7U
#define CAVE_TOP_Y          17
#define CAVE_BOT_Y          166
#define CAVE_MAX_DRIPS      12U
#define CAVE_MAX_DEBRIS     24U
#define CAVE_MIN_DRIP_LEN   6U
#define CAVE_FALLS_TO_WIPE  3U
#define CAVE_GROWTH_Q       8U  /* 2.0 px per keystroke (quarter-pixel fixed point) */
#define CAVE_DRIP_EVERY     3U  /* Keystrokes per column per droplet detachment */
#define CAVE_MAX_HEIGHT     76U /* Max stalactite length (px) before ceiling fracture */
#define CAVE_MAX_STAG_H     46U /* Max stalagmite height (px) above floor */
#define CAVE_BAT_EVERY      50U /* Keystrokes between swooping cave bats */

enum cave_phase_id {
    CAVE_PHASE_IDLE = 0,
    CAVE_PHASE_CRACK,
    CAVE_PHASE_FALL,
    CAVE_PHASE_SHATTER,
    CAVE_PHASE_CASCADE,
};

struct cave_drip {
    bool active;
    uint8_t col;
    uint8_t splash;
    int16_t x;
    int16_t y_fp;
    int16_t vy_fp;
    int16_t impact_y;
};

struct cave_debris {
    bool active;
    uint8_t size;
    uint8_t life;
    int16_t x_fp;
    int16_t y_fp;
    int16_t vx_fp;
    int16_t vy_fp;
};

struct cave_bat_state {
    bool active;
    int8_t dir;
    int8_t next_dir;
    int16_t x;
    int16_t y_base;
    uint16_t tick;
};

static const int16_t cave_col_x[CAVE_COLS] = {12, 32, 52, 72, 92, 112, 132};

/* 13x7 scalloped cave bat bitmaps (3 poses cycled 0->1->2->1; bit 12 = leftmost px) */
static const uint16_t cave_bat_sprites[3][7] = {
    {0x1001U, 0x1803U, 0x1C57U, 0x0FFEU, 0x03F8U, 0x00E0U, 0x00A0U}, /* Wings UP */
    {0x0000U, 0x00A0U, 0x0FFEU, 0x1FFFU, 0x1B7BU, 0x10E1U, 0x0000U}, /* Wings MID */
    {0x00A0U, 0x01F0U, 0x07FCU, 0x0E77U, 0x1843U, 0x1001U, 0x0000U}, /* Wings DOWN */
};
static const uint8_t cave_bat_cycle[4] = {0U, 1U, 2U, 1U};
static const int8_t cave_bat_swoop_dy[8] = {0, -2, -3, -2, 0, 2, 3, 2};

static uint16_t cave_stal_len_q[CAVE_COLS];
static uint16_t cave_stag_len_q[CAVE_COLS];
static uint8_t cave_rubble_h[CAVE_COLS];
static uint8_t cave_drip_accum[CAVE_COLS];
static uint8_t cave_col_seed[CAVE_COLS];
static struct cave_drip cave_drips[CAVE_MAX_DRIPS];
static struct cave_debris cave_debris[CAVE_MAX_DEBRIS];
static struct cave_bat_state cave_bat = {.next_dir = 1};

static bool cave_initialized = false;
static uint16_t cave_geo_seed = 17U;
static enum cave_phase_id cave_phase = CAVE_PHASE_IDLE;
static uint8_t cave_break_col = 0U;
static uint8_t cave_phase_tick = 0U;
static uint8_t cave_fall_orig_len = 0U;
static uint8_t cave_fall_len = 0U;
static int16_t cave_fall_y_fp = 0;
static int16_t cave_fall_vy_fp = 0;
static int16_t cave_impact_y = 160;
static int8_t cave_shake_y = 0;
static uint8_t cave_fallen_count = 0U;
static uint8_t cave_bat_key_count = 0U;
static bool cave_anim_active = false;
static int64_t cave_last_tick_ms = 0;

/* Cached static cavern background (rows CAVE_TOP_Y..CAVE_BOT_Y, 150 * 18 = 2,700 B RAM) */
#define CAVE_BG_ROWS (CAVE_BOT_Y - CAVE_TOP_Y + 1)
static uint8_t cave_bg_cache[CAVE_BG_ROWS * ((PROC_W + 7U) / 8U)];
static bool cave_bg_cache_valid = false;
static uint16_t cave_bg_cache_seed = 0U;
#endif /* SCREEN_ENABLE_CAVE_FORMATIONS */

/* Forward declarations for work items */
static void proc_render_active_locked(void);
static void proc_sync_timers_locked(void);

static void proc_redraw_work_cb(struct k_work *work);
K_WORK_DEFINE(proc_redraw_work, proc_redraw_work_cb);

#ifdef SCREEN_ENABLE_SEISMOGRAPH
static void seismo_tick_work_cb(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(seismo_tick_work, seismo_tick_work_cb);
#endif
#ifdef SCREEN_ENABLE_ODOMETER_WPM
static void odo_roll_work_cb(struct k_work *work);
static void wpm_sec_work_cb(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(odo_roll_work, odo_roll_work_cb);
K_WORK_DELAYABLE_DEFINE(wpm_sec_work, wpm_sec_work_cb);
#endif
#ifdef SCREEN_ENABLE_FALLING_SAND
static void sand_tick_work_cb(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(sand_tick_work, sand_tick_work_cb);
#endif
#ifdef SCREEN_ENABLE_CAVE_FORMATIONS
static void cave_tick_work_cb(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(cave_tick_work, cave_tick_work_cb);
#endif

/* ---------------------------------------------------------------------------
 * Mode 1: Seismograph logic & renderer
 * --------------------------------------------------------------------------- */
#ifdef SCREEN_ENABLE_SEISMOGRAPH
static void seismo_on_key_locked(uint16_t delta_ms, bool is_mod) {
    uint16_t clamped = delta_ms;
    if (clamped < 40U) {
        clamped = 40U;
    } else if (clamped > 700U) {
        clamped = 700U;
    }

    int16_t spike = (int16_t)(14U + (((uint32_t)(700U - clamped) * 34U) / 660U));
    if (delta_ms > 0U && delta_ms < 130U) {
        spike += 6;
    }
    if (is_mod) {
        spike += 8;
    }
    if (spike > 54) {
        spike = 54;
    }

    seismo_sign = (int8_t)(-seismo_sign);
    if (spike > seismo_energy) {
        seismo_energy = spike;
    }
    seismo_idle_ticks = 0U;
    seismo_active = true;
    seismo_last_ms = delta_ms;
}

static void seismo_tick_locked(void) {
    memmove(&seismo_trace[0], &seismo_trace[1], SEISMO_W - 1U);
    memmove(&seismo_layer_tick[0], &seismo_layer_tick[1], SEISMO_W - 1U);
    seismo_layer_tick[SEISMO_W - 1U] = 0U;
    seismo_grid_ofs = (uint8_t)((seismo_grid_ofs + 1U) % 24U);

    int8_t sample = 0;
    if (seismo_energy > 1) {
        sample = (int8_t)(seismo_sign * seismo_energy);
        seismo_sign = (int8_t)(-seismo_sign);
        seismo_energy = (int16_t)((seismo_energy * 56) / 100);
        seismo_idle_ticks = 0U;
    } else {
        seismo_energy = 0;
        if (seismo_idle_ticks < SEISMO_IDLE_TICKS) {
            seismo_idle_ticks++;
        }
    }
    seismo_trace[SEISMO_W - 1U] = sample;

    if (seismo_idle_ticks >= SEISMO_IDLE_TICKS) {
        seismo_active = false;
    }
}

static void render_seismograph_locked(void) {
    keylog_canvas_draw_rect(0, 0, PROC_W, PROC_H, true);

    /* Header (y=1..16): 5x7 Title + 4x4 5-dot BT + 5x7 Full Layer Name Badge */
    draw_text_5x7("SEISMO", 4, 5, true);
    draw_bt_dots(45, 7, cached_bt_idx, cached_bt_conn, 4);
    const char *lname = get_layer_full_name(cached_layer);
    int16_t text_w = (int16_t)(strlen(lname) * 6U - 1U);
    int16_t bw = (int16_t)(text_w + 6);
    int16_t bx = (int16_t)(PROC_W - 3 - bw);
    keylog_canvas_fill_rect(bx, 3, bw, 11, true);
    draw_text_5x7(lname, (int16_t)(bx + 3), 5, false);
    keylog_canvas_draw_hline(1, 16, PROC_W - 2, true);

    /* Drum area: x=1..142, y=17..150, center y=84 */
    const int16_t y_mid = 84;
    for (int16_t x = 2; x < PROC_W - 2; x = (int16_t)(x + 4)) {
        keylog_canvas_draw_pixel(x, y_mid, true);
    }
    for (int16_t x = 2; x < PROC_W - 2; x = (int16_t)(x + 8)) {
        keylog_canvas_draw_pixel(x, (int16_t)(y_mid - 28), true);
        keylog_canvas_draw_pixel(x, (int16_t)(y_mid + 28), true);
    }

    for (int16_t x = 1; x < PROC_W - 1; x++) {
        if (((x + seismo_grid_ofs) % 24) == 0) {
            keylog_canvas_draw_vline(x, 17, 3, true);
            keylog_canvas_draw_vline(x, 148, 3, true);
        }
    }

    for (uint16_t i = 0U; i < SEISMO_W; i++) {
        if (seismo_layer_tick[i] != 0U) {
            int16_t x = (int16_t)(1 + i);
            for (int16_t y = 22; y < 146; y = (int16_t)(y + 3)) {
                keylog_canvas_draw_pixel(x, y, true);
            }
            keylog_canvas_fill_rect((int16_t)(x - 1), 18, 3, 3, true);
        }
    }

    for (uint16_t i = 0U; i < SEISMO_W; i++) {
        int16_t x = (int16_t)(1 + i);
        int16_t y = (int16_t)(y_mid - seismo_trace[i]);
        if (i == 0U) {
            keylog_canvas_draw_pixel(x, y, true);
        } else {
            int16_t prev_y = (int16_t)(y_mid - seismo_trace[i - 1U]);
            int16_t y0 = (prev_y < y) ? prev_y : y;
            int16_t y1 = (prev_y > y) ? prev_y : y;
            keylog_canvas_draw_vline(x, y0, (int16_t)(y1 - y0 + 1), true);
        }
    }

    int16_t cur_y = (int16_t)(y_mid - seismo_trace[SEISMO_W - 1U]);
    keylog_canvas_fill_rect(PROC_W - 4, (int16_t)(cur_y - 1), 3, 3, true);

    /* Footer bar (y=151..166) in 5x7 */
    keylog_canvas_draw_hline(1, 151, PROC_W - 2, true);
    char int_buf[16];
    if (seismo_last_ms > 0U) {
        uint16_t shown = (seismo_last_ms > 999U) ? 999U : seismo_last_ms;
        snprintf(int_buf, sizeof(int_buf), "INT:%03uMS", shown);
    } else {
        snprintf(int_buf, sizeof(int_buf), "INT:---MS");
    }
    draw_text_5x7(int_buf, 4, 156, true);

    const char *st = (cached_layer == 4U) ? "MOUSE" : (seismo_active ? "LIVE" : "IDLE");
    int16_t st_w = (int16_t)(strlen(st) * 6U - 1U);
    draw_text_5x7(st, (int16_t)(PROC_W - 12 - st_w), 156, true);
    if (seismo_active && cached_layer != 4U) {
        keylog_canvas_fill_rect(PROC_W - 9, 156, 5, 7, true);
    } else {
        keylog_canvas_draw_rect(PROC_W - 9, 156, 5, 7, true);
    }
}
#endif /* SCREEN_ENABLE_SEISMOGRAPH */

/* ---------------------------------------------------------------------------
 * Mode 2: Mechanical Odometer + WPM Sparkline logic & renderer
 * --------------------------------------------------------------------------- */
#ifdef SCREEN_ENABLE_ODOMETER_WPM
static void draw_digit_6x9_clipped(uint8_t digit, int16_t x, int16_t y, int16_t clip_y0,
                                   int16_t clip_y1) {
    const uint8_t *rows = proc_digits_6x9[digit % 10U];
    for (int16_t r = 0; r < 9; r++) {
        uint8_t bits = rows[r];
        for (int16_t c = 0; c < 6; c++) {
            if (bits & (0x20U >> c)) {
                for (int16_t sy = 0; sy < 2; sy++) {
                    int16_t py = (int16_t)(y + r * 2 + sy);
                    if (py < clip_y0 || py >= clip_y1) {
                        continue;
                    }
                    int16_t px = (int16_t)(x + c * 2);
                    keylog_canvas_draw_pixel(px, py, true);
                    keylog_canvas_draw_pixel((int16_t)(px + 1), py, true);
                }
            }
        }
    }
}

static void wpm_prune_and_compute_locked(int64_t now_ms) {
    uint8_t valid = 0U;
    for (uint8_t i = 0U; i < wpm_ring_count; i++) {
        uint8_t idx = (uint8_t)((wpm_ring_head + WPM_RING_CAP - 1U - i) % WPM_RING_CAP);
        if ((now_ms - wpm_key_times[idx]) <= 5000LL) {
            valid++;
        } else {
            break;
        }
    }
    wpm_ring_count = valid;
    uint16_t wpm = (uint16_t)(((uint16_t)valid * 12U + 2U) / 5U);
    if (wpm > 255U) {
        wpm = 255U;
    }
    current_wpm = (uint8_t)wpm;
    if (current_wpm > peak_wpm) {
        peak_wpm = current_wpm;
    }
}

static void odo_on_key_locked(int64_t now_ms) {
    odo_session_keys++;
    uint32_t val = odo_session_keys % 1000000U;
    for (int i = (int)ODO_DIGITS - 1; i >= 0; i--) {
        uint8_t d = (uint8_t)(val % 10U);
        val /= 10U;
        if (d != odo_curr[i]) {
            odo_prev[i] = odo_curr[i];
            odo_curr[i] = d;
            odo_roll[i] = 3U;
            odo_roll_active = true;
        }
    }

    wpm_key_times[wpm_ring_head] = now_ms;
    wpm_ring_head = (uint8_t)((wpm_ring_head + 1U) % WPM_RING_CAP);
    if (wpm_ring_count < WPM_RING_CAP) {
        wpm_ring_count++;
    }
    wpm_prune_and_compute_locked(now_ms);
    wpm_timer_active = true;
}

static void odo_reset_session_locked(void) {
    odo_session_keys = 0U;
    memset(odo_curr, 0, sizeof(odo_curr));
    memset(odo_prev, 0, sizeof(odo_prev));
    memset(odo_roll, 0, sizeof(odo_roll));
    odo_roll_active = false;
    wpm_ring_head = 0U;
    wpm_ring_count = 0U;
    memset(wpm_buckets, 0, sizeof(wpm_buckets));
    current_wpm = 0U;
    peak_wpm = 0U;
    wpm_timer_active = false;
}

static void render_odometer_wpm_locked(void) {
    keylog_canvas_draw_rect(0, 0, PROC_W, PROC_H, true);

    /* Header (y=1..16): 5x7 Title + 4x4 5-dot BT + 5x7 Full Layer Name Badge */
    draw_text_5x7("ODOM", 4, 5, true);
    draw_bt_dots(33, 7, cached_bt_idx, cached_bt_conn, 4);
    const char *lname = get_layer_full_name(cached_layer);
    int16_t text_w = (int16_t)(strlen(lname) * 6U - 1U);
    int16_t bw = (int16_t)(text_w + 6);
    keylog_canvas_fill_rect((int16_t)(PROC_W - 3 - bw), 3, bw, 11, true);
    draw_text_5x7(lname, (int16_t)(PROC_W - 3 - bw + 3), 5, false);
    keylog_canvas_draw_hline(1, 16, PROC_W - 2, true);

    /* 6-Digit Mechanical Odometer Drums (y=21..53) */
    const int16_t box_w = 20;
    const int16_t box_h = 33;
    const int16_t gap = 2;
    const int16_t start_x = 7;
    const int16_t start_y = 21;

    for (uint8_t i = 0U; i < ODO_DIGITS; i++) {
        int16_t bx = (int16_t)(start_x + i * (box_w + gap));
        keylog_canvas_draw_rect(bx, start_y, box_w, box_h, true);
        for (int16_t x = (int16_t)(bx + 2); x < bx + box_w - 2; x = (int16_t)(x + 2)) {
            keylog_canvas_draw_pixel(x, (int16_t)(start_y + 2), true);
            keylog_canvas_draw_pixel(x, (int16_t)(start_y + box_h - 3), true);
        }

        int16_t clip_y0 = (int16_t)(start_y + 3);
        int16_t clip_y1 = (int16_t)(start_y + box_h - 3);
        int16_t digit_x = (int16_t)(bx + 4);
        int16_t rest_y = (int16_t)(start_y + 7);

        if (odo_roll[i] > 0U) {
            int16_t dy = (int16_t)(((4U - odo_roll[i]) * 26U) / 4U);
            draw_digit_6x9_clipped(odo_prev[i], digit_x, (int16_t)(rest_y - dy), clip_y0, clip_y1);
            draw_digit_6x9_clipped(odo_curr[i], digit_x, (int16_t)(rest_y + (26 - dy)), clip_y0,
                                   clip_y1);
        } else {
            draw_digit_6x9_clipped(odo_curr[i], digit_x, rest_y, clip_y0, clip_y1);
        }
    }

    /* Clean mid telemetry strip (y=57..66): PEAK WPM only (plus PAUSED on Mouse layer) */
    char buf[16];
    snprintf(buf, sizeof(buf), "PEAK:%03u", peak_wpm);
    draw_text_5x7(buf, 7, 58, true);
    if (cached_layer == 4U) {
        draw_text_5x7("PAUSED", PROC_W - 7 - 35, 58, true);
    }
    keylog_canvas_draw_hline(1, 68, PROC_W - 2, true);

    /* Large WPM Readout (y=72..92) */
    uint8_t d0 = (uint8_t)((current_wpm / 100U) % 10U);
    uint8_t d1 = (uint8_t)((current_wpm / 10U) % 10U);
    uint8_t d2 = (uint8_t)(current_wpm % 10U);
    draw_digit_6x9_clipped(d0, 7, 73, 69, 96);
    draw_digit_6x9_clipped(d1, 23, 73, 69, 96);
    draw_digit_6x9_clipped(d2, 39, 73, 69, 96);
    draw_text_5x7("WPM", 58, 84, true);

    /* Auto-scaled ceiling (multiples of 20, min 60) */
    uint16_t max_b = 60U;
    for (uint8_t i = 0U; i < WPM_BUCKETS; i++) {
        if (wpm_buckets[i] > max_b) {
            max_b = wpm_buckets[i];
        }
    }
    max_b = ((max_b + 19U) / 20U) * 20U;
    uint16_t mid_b = max_b / 2U;

    const int16_t chart_x = 23;
    const int16_t chart_y = 99;
    const int16_t chart_w = 120;
    const int16_t chart_h = 52;

    /* Left Y-axis scale labels (0 / mid / max) in 5x7 */
    snprintf(buf, sizeof(buf), "%3u", max_b);
    draw_text_5x7(buf, 3, (int16_t)(chart_y - 3), true);
    snprintf(buf, sizeof(buf), "%3u", mid_b);
    draw_text_5x7(buf, 3, (int16_t)(chart_y + (chart_h / 2) - 3), true);
    draw_text_5x7("  0", 3, (int16_t)(chart_y + chart_h - 6), true);

    /* Axes & ticks */
    keylog_canvas_draw_hline((int16_t)(chart_x - 1), (int16_t)(chart_y + chart_h),
                             (int16_t)(chart_w + 1), true);
    keylog_canvas_draw_vline((int16_t)(chart_x - 1), chart_y, (int16_t)(chart_h + 1), true);
    keylog_canvas_draw_pixel((int16_t)(chart_x - 2), chart_y, true);
    keylog_canvas_draw_pixel((int16_t)(chart_x - 2), (int16_t)(chart_y + chart_h / 2), true);
    keylog_canvas_draw_pixel((int16_t)(chart_x - 2), (int16_t)(chart_y + chart_h), true);

    for (int16_t x = chart_x; x < chart_x + chart_w - 1; x = (int16_t)(x + 4)) {
        keylog_canvas_draw_pixel(x, chart_y, true);
        keylog_canvas_draw_pixel(x, (int16_t)(chart_y + chart_h / 2), true);
    }

    int16_t prev_top_y = (int16_t)(chart_y + chart_h);
    for (uint8_t i = 0U; i < WPM_BUCKETS; i++) {
        uint8_t v = wpm_buckets[i];
        int16_t bar_h = (int16_t)(((uint32_t)v * (uint32_t)chart_h + (max_b / 2U)) / max_b);
        if (bar_h > chart_h) {
            bar_h = chart_h;
        }
        int16_t bx = (int16_t)(chart_x + i * 2U);
        int16_t top_y = (int16_t)(chart_y + chart_h - bar_h);
        if (bar_h > 0) {
            keylog_canvas_draw_vline(bx, top_y, bar_h, true);
            for (int16_t py = top_y; py < chart_y + chart_h; py = (int16_t)(py + 2)) {
                if (bx + 1 < PROC_W - 1) {
                    keylog_canvas_draw_pixel((int16_t)(bx + 1), py, true);
                }
            }
        }
        if (i > 0U && (bar_h > 0 || wpm_buckets[i - 1U] > 0U)) {
            int16_t y0 = (prev_top_y < top_y) ? prev_top_y : top_y;
            int16_t y1 = (prev_top_y > top_y) ? prev_top_y : top_y;
            keylog_canvas_draw_vline(bx, y0, (int16_t)(y1 - y0 + 1), true);
        }
        prev_top_y = top_y;
    }

    draw_text_5x7("-60S", 21, 157, true);
    draw_text_5x7("-30S", 70, 157, true);
    draw_text_5x7("NOW", 122, 157, true);
}
#endif /* SCREEN_ENABLE_ODOMETER_WPM */

/* ---------------------------------------------------------------------------
 * Mode 3: Falling Sand Pile logic & renderer (Fixed Physical Light Mode)
 * --------------------------------------------------------------------------- */
#ifdef SCREEN_ENABLE_FALLING_SAND
static void sand_compute_stats_locked(void) {
    uint16_t count = 0U;
    uint8_t min_y = SAND_H;
    for (uint8_t y = 0U; y < SAND_H; y++) {
        for (uint8_t x = 0U; x < SAND_W; x++) {
            if (sand_get(sand_grid, x, y)) {
                count++;
                if (y < min_y) {
                    min_y = y;
                }
            }
        }
    }
    sand_grain_count = count;
    sand_max_row = min_y;
}

static void sand_drop_col_locked(uint8_t col) {
    if (sand_wind_frames > 0U) {
        return;
    }
    uint8_t cx = col10_to_sand_x[col % 10U];
    uint8_t count = (uint8_t)(2U + (session_keys & 1U));
    static const int8_t offsets[3] = {0, -1, 1};
    for (uint8_t i = 0U; i < count; i++) {
        int16_t gx = (int16_t)cx + offsets[i];
        if (gx < 1) {
            gx = 1;
        } else if (gx > (int16_t)(SAND_W - 2U)) {
            gx = (int16_t)(SAND_W - 2U);
        }
        uint8_t gy = (i == 2U) ? 7U : 6U; /* Drop below 2x top HUD ribbon (y=18px) */
        if (!sand_get(sand_grid, (uint8_t)gx, gy)) {
            sand_set(sand_grid, (uint8_t)gx, gy, true);
        }
    }
    sand_active = true;
}

static void sand_trigger_wind_locked(void) {
    if (sand_grain_count == 0U && !sand_active) {
        return;
    }
    sand_wind_frames = 18U;
    sand_active = true;
}

static void sand_tick_locked(void) {
    if (sand_wind_frames > 0U) {
        memset(sand_next, 0, sizeof(sand_next));
        uint16_t remaining = 0U;
        for (uint8_t y = 0U; y < SAND_H; y++) {
            for (uint8_t x = 0U; x < SAND_W; x++) {
                if (!sand_get(sand_grid, x, y)) {
                    continue;
                }
                uint8_t speed =
                    (uint8_t)(2U + ((SAND_H - y) >> 4) + ((x + y + sand_wind_frames) & 1U));
                uint8_t nx = (uint8_t)(x + speed);
                int16_t ny = (int16_t)y - (((x + sand_wind_frames) % 3U == 0U && y > 2U) ? 1 : 0);
                if (ny < 0) {
                    ny = 0;
                }
                if (nx < SAND_W) {
                    sand_set(sand_next, nx, (uint8_t)ny, true);
                    remaining++;
                }
            }
        }
        memcpy(sand_grid, sand_next, sizeof(sand_grid));
        sand_wind_frames--;
        sand_compute_stats_locked();
        if (remaining == 0U || sand_wind_frames == 0U) {
            memset(sand_grid, 0, sizeof(sand_grid));
            sand_wind_frames = 0U;
            sand_active = false;
            sand_compute_stats_locked();
        }
        return;
    }

    bool moved = false;
    sand_scan_flip = !sand_scan_flip;

    for (int y = (int)SAND_H - 2; y >= 0; y--) {
        for (uint8_t i = 0U; i < SAND_W; i++) {
            uint8_t x = sand_scan_flip ? (uint8_t)(SAND_W - 1U - i) : i;
            if (!sand_get(sand_grid, x, (uint8_t)y)) {
                continue;
            }
            if (!sand_get(sand_grid, x, (uint8_t)(y + 1))) {
                sand_set(sand_grid, x, (uint8_t)(y + 1), true);
                sand_set(sand_grid, x, (uint8_t)y, false);
                moved = true;
            } else {
                bool left_first = (((uint8_t)(x + y + (sand_scan_flip ? 1U : 0U))) & 1U) == 0U;
                int8_t dx1 = left_first ? -1 : 1;
                int8_t dx2 = (int8_t)(-dx1);
                int16_t nx1 = (int16_t)x + dx1;
                int16_t nx2 = (int16_t)x + dx2;

                if (nx1 >= 0 && nx1 < (int16_t)SAND_W &&
                    !sand_get(sand_grid, (uint8_t)nx1, (uint8_t)(y + 1))) {
                    sand_set(sand_grid, (uint8_t)nx1, (uint8_t)(y + 1), true);
                    sand_set(sand_grid, x, (uint8_t)y, false);
                    moved = true;
                } else if (nx2 >= 0 && nx2 < (int16_t)SAND_W &&
                           !sand_get(sand_grid, (uint8_t)nx2, (uint8_t)(y + 1))) {
                    sand_set(sand_grid, (uint8_t)nx2, (uint8_t)(y + 1), true);
                    sand_set(sand_grid, x, (uint8_t)y, false);
                    moved = true;
                }
            }
        }
    }

    sand_compute_stats_locked();
    if (!moved) {
        if (sand_max_row <= (SAND_H / 4U)) {
            sand_trigger_wind_locked();
        } else {
            sand_active = false;
        }
    }
}

static void render_falling_sand_locked(void) {
    /* Top ribbon (y=0..15): 2x larger BT dots, L/R battery text (+ USB charging), layer box */
    draw_bt_dots(3, 5, cached_bt_idx, cached_bt_conn, 5);

    char bbuf[8];
    snprintf(bbuf, sizeof(bbuf), "L%u%s", cached_bat_l, cached_chg_l ? "+" : "");
    draw_text_3x5_scaled(bbuf, 40, 3, true, 2U);
    snprintf(bbuf, sizeof(bbuf), "R%u", cached_bat_r);
    draw_text_3x5_scaled(bbuf, 84, 3, true, 2U);

    /* 2x larger compact single-digit layer box (15x14 px, 6x10 digit inside) */
    keylog_canvas_draw_rect(PROC_W - 18, 1, 15, 14, true);
    snprintf(bbuf, sizeof(bbuf), "%u", cached_layer);
    draw_text_3x5_scaled(bbuf, PROC_W - 13, 3, true, 2U);

    /* Subtle column drop ticks below top ribbon (y=16..17) */
    for (uint8_t c = 0U; c < 10U; c++) {
        int16_t px = (int16_t)(col10_to_sand_x[c] * 3U + 1U);
        keylog_canvas_draw_vline(px, 16, 2, true);
    }

    /* 1px floor line */
    keylog_canvas_draw_hline(0, PROC_H - 1, PROC_W, true);

    /* 3x3 px sand grains */
    for (uint8_t y = 0U; y < SAND_H; y++) {
        int16_t py = (int16_t)(y * 3U);
        for (uint8_t x = 0U; x < SAND_W; x++) {
            if (sand_get(sand_grid, x, y)) {
                keylog_canvas_fill_rect((int16_t)(x * 3U), py, 3, 3, true);
            }
        }
    }

    /* Horizontal wind streaks during wind-gust clear */
    if (sand_wind_frames > 0U) {
        int16_t phase = (int16_t)((18U - sand_wind_frames) * 19U);
        for (int16_t i = 0; i < 6; i++) {
            int16_t wy = (int16_t)(24 + i * 24 + ((sand_wind_frames * 3U) % 7U));
            int16_t wx = (int16_t)(((phase + i * 37) % (PROC_W + 40)) - 30);
            int16_t wlen = (int16_t)(18 + (i % 3) * 10);
            keylog_canvas_draw_hline(wx, wy, wlen, true);
        }
    }
}
#endif /* SCREEN_ENABLE_FALLING_SAND */

/* ---------------------------------------------------------------------------
 * Mode 4: Live 36-Key Ghost Layout & Session Heatmap (Purely Event-Driven)
 * --------------------------------------------------------------------------- */
#ifdef SCREEN_ENABLE_HEATMAP_36
static uint8_t heat_level(uint16_t count, uint16_t max_c) {
    if (count == 0U) {
        return 0U;
    }
    uint16_t denom = (max_c < 4U) ? 4U : max_c;
    uint32_t scaled = ((uint32_t)count * 100U) / (uint32_t)denom;
    if (scaled <= 25U) {
        return 1U;
    }
    if (scaled <= 50U) {
        return 2U;
    }
    if (scaled <= 75U) {
        return 3U;
    }
    return 4U;
}

static void draw_heatmap_keycap(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t level,
                                bool is_pressed) {
    if (is_pressed) {
        keylog_canvas_fill_rect(x, y, w, h, true);
        keylog_canvas_draw_rect((int16_t)(x + 1), (int16_t)(y + 1), (int16_t)(w - 2),
                                (int16_t)(h - 2), false);
        keylog_canvas_fill_rect((int16_t)(x + 2), (int16_t)(y + 2), (int16_t)(w - 4),
                                (int16_t)(h - 4), true);
        return;
    }

    keylog_canvas_draw_rect(x, y, w, h, true);
    uint8_t thresh = (uint8_t)(level * 4U);
    if (thresh == 0U) {
        return;
    }

    for (int16_t py = (int16_t)(y + 2); py < y + h - 2; py++) {
        uint8_t by = (uint8_t)((py & 3) << 2);
        for (int16_t px = (int16_t)(x + 2); px < x + w - 2; px++) {
            if (bayer_4x4[by | (uint8_t)(px & 3)] < thresh) {
                keylog_canvas_draw_pixel(px, py, true);
            }
        }
    }
}

static void heat_reset_session_locked(void) {
    memset(heat_counts, 0, sizeof(heat_counts));
    heat_max_count = 0U;
}

static void render_heatmap_36_locked(void) {
    keylog_canvas_draw_rect(0, 0, PROC_W, PROC_H, true);

    const int16_t kw = 24;
    const int16_t kh = 15;
    const int16_t gx = 3;
    const int16_t gy = 2;
    const int16_t x0 = 6;

    /* Left Half (Top): 3x5 main keys (0..14) + 3 right-aligned thumbs (15..17) */
    const int16_t left_y0 = 4;
    for (int16_t r = 0; r < 3; r++) {
        for (int16_t c = 0; c < 5; c++) {
            uint8_t idx = (uint8_t)(r * 5 + c);
            uint8_t lv = heat_level(heat_counts[idx], heat_max_count);
            draw_heatmap_keycap((int16_t)(x0 + c * (kw + gx)), (int16_t)(left_y0 + r * (kh + gy)),
                                kw, kh, lv, heat_down[idx] != 0U);
        }
    }
    for (int16_t t = 0; t < 3; t++) {
        uint8_t idx = (uint8_t)(15 + t);
        uint8_t lv = heat_level(heat_counts[idx], heat_max_count);
        draw_heatmap_keycap((int16_t)(x0 + (t + 2) * (kw + gx)),
                            (int16_t)(left_y0 + 3 * (kh + gy)), kw, kh, lv, heat_down[idx] != 0U);
    }

    /* Left corner: 16x8 Battery badge + 5x7 % (+ USB charging) and 4x4 5-dot BT */
    int16_t l_cy = (int16_t)(left_y0 + 3 * (kh + gy));
    char bbuf[12];
    draw_battery_badge(x0, l_cy, cached_bat_l);
    snprintf(bbuf, sizeof(bbuf), "%u%%%s", cached_bat_l, cached_chg_l ? "+" : "");
    draw_text_5x7(bbuf, (int16_t)(x0 + 18), (int16_t)(l_cy + 1), true);
    draw_bt_dots(x0, (int16_t)(l_cy + 11), cached_bt_idx, cached_bt_conn, 4);

    /* Center gap (y=72..95): Large 2x full-name active-layer badge */
    keylog_canvas_draw_hline(6, 84, 34, true);
    keylog_canvas_draw_hline(PROC_W - 40, 84, 34, true);
    const char *lname = get_layer_full_name(cached_layer);
    int16_t text_w = (int16_t)(strlen(lname) * 8U - 2U);
    int16_t bw = (int16_t)(text_w + 12);
    if (bw < 52) {
        bw = 52;
    }
    int16_t bx = (int16_t)((PROC_W - bw) / 2);
    keylog_canvas_fill_rect(bx, 76, bw, 16, true);
    draw_text_3x5_scaled(lname, (int16_t)(bx + (bw - text_w) / 2), 79, false, 2U);

    /* Right Half (Bottom): 3x5 main keys (18..32) + 3 left-aligned thumbs (33..35) */
    const int16_t right_y0 = 98;
    for (int16_t r = 0; r < 3; r++) {
        for (int16_t c = 0; c < 5; c++) {
            uint8_t idx = (uint8_t)(18 + r * 5 + c);
            uint8_t lv = heat_level(heat_counts[idx], heat_max_count);
            draw_heatmap_keycap((int16_t)(x0 + c * (kw + gx)), (int16_t)(right_y0 + r * (kh + gy)),
                                kw, kh, lv, heat_down[idx] != 0U);
        }
    }
    for (int16_t t = 0; t < 3; t++) {
        uint8_t idx = (uint8_t)(33 + t);
        uint8_t lv = heat_level(heat_counts[idx], heat_max_count);
        draw_heatmap_keycap((int16_t)(x0 + t * (kw + gx)), (int16_t)(right_y0 + 3 * (kh + gy)), kw,
                            kh, lv, heat_down[idx] != 0U);
    }

    /* Right corner: 16x8 Battery badge + 5x7 % and 5x7 MAX count */
    int16_t r_cx = (int16_t)(x0 + 3 * (kw + gx) + 1);
    int16_t r_cy = (int16_t)(right_y0 + 3 * (kh + gy));
    draw_battery_badge(r_cx, r_cy, cached_bat_r);
    snprintf(bbuf, sizeof(bbuf), "%u%%", cached_bat_r);
    draw_text_5x7(bbuf, (int16_t)(r_cx + 19), (int16_t)(r_cy + 1), true);
    uint16_t shown_max = (heat_max_count > 999U) ? 999U : heat_max_count;
    snprintf(bbuf, sizeof(bbuf), "MAX:%u", shown_max);
    draw_text_5x7(bbuf, r_cx, (int16_t)(r_cy + 10), true);
}
#endif /* SCREEN_ENABLE_HEATMAP_36 */

/* ---------------------------------------------------------------------------
 * Mode 5: Cave Formations (7-Col Karst Grotto, 3-Fall Wipe, Dank BG, Bat)
 * --------------------------------------------------------------------------- */
#ifdef SCREEN_ENABLE_CAVE_FORMATIONS
static uint32_t cave_hash(uint32_t v) {
    uint32_t x = v ^ 0x5bd1e995U;
    x = (x ^ (x >> 13)) * 0x27d4eb2dU;
    return x ^ (x >> 15);
}

static void cave_init_seeds_locked(void) {
    for (uint8_t c = 0U; c < CAVE_COLS; c++) {
        cave_col_seed[c] = (uint8_t)(cave_hash((uint32_t)cave_geo_seed * 97U + c * 31U + 7U) & 0xFFU);
    }
    cave_initialized = true;
}

static void cave_ensure_init_locked(void) {
    if (!cave_initialized) {
        cave_init_seeds_locked();
    }
}

static bool cave_has_active_motion_locked(void) {
    if (cave_phase != CAVE_PHASE_IDLE || cave_bat.active) {
        return true;
    }
    for (uint8_t i = 0U; i < CAVE_MAX_DRIPS; i++) {
        if (cave_drips[i].active) {
            return true;
        }
    }
    for (uint8_t i = 0U; i < CAVE_MAX_DEBRIS; i++) {
        if (cave_debris[i].active) {
            return true;
        }
    }
    return false;
}

static void cave_reset_all_locked(bool advance_seed, bool clear_bat) {
    memset(cave_stal_len_q, 0, sizeof(cave_stal_len_q));
    memset(cave_stag_len_q, 0, sizeof(cave_stag_len_q));
    memset(cave_rubble_h, 0, sizeof(cave_rubble_h));
    memset(cave_drip_accum, 0, sizeof(cave_drip_accum));
    memset(cave_drips, 0, sizeof(cave_drips));
    memset(cave_debris, 0, sizeof(cave_debris));
    cave_phase = CAVE_PHASE_IDLE;
    cave_phase_tick = 0U;
    cave_shake_y = 0;
    cave_fallen_count = 0U;
    if (clear_bat) {
        cave_bat_key_count = 0U;
        cave_bat.active = false;
    }
    if (advance_seed) {
        cave_geo_seed = (uint16_t)(cave_geo_seed + 13U);
        cave_init_seeds_locked();
    } else {
        cave_ensure_init_locked();
    }
    cave_anim_active = cave_has_active_motion_locked();
}

static int16_t cave_ceil_crust(int16_t x) {
    uint32_t ux = (uint32_t)x;
    uint32_t arch = 0U;
    if (x < 16) {
        uint32_t d = (uint32_t)(16 - x);
        arch = (d * d) / 36U;
    } else if (x > 127) {
        uint32_t d = (uint32_t)(x - 127);
        arch = (d * d) / 36U;
    }
    if (arch > 8U) {
        arch = 8U;
    }
    uint32_t wave = cave_hash((ux >> 2) + (uint32_t)cave_geo_seed * 7U) % 3U;
    uint32_t micro = cave_hash(ux + (uint32_t)cave_geo_seed * 19U) & 1U;
    return (int16_t)(2U + wave + micro + arch);
}

static int16_t cave_floor_crust(int16_t x) {
    uint32_t ux = (uint32_t)x;
    uint32_t arch = 0U;
    if (x < 14) {
        uint32_t d = (uint32_t)(14 - x);
        arch = (d * d) / 42U;
    } else if (x > 129) {
        uint32_t d = (uint32_t)(x - 129);
        arch = (d * d) / 42U;
    }
    if (arch > 5U) {
        arch = 5U;
    }
    uint32_t wave = cave_hash((ux >> 2) + (uint32_t)cave_geo_seed * 13U + 53U) % 2U;
    uint32_t micro = cave_hash(ux + (uint32_t)cave_geo_seed * 29U + 11U) & 1U;
    return (int16_t)(2U + wave + micro + arch);
}

static int16_t cave_side_wall_w(int16_t y, bool is_right) {
    int16_t dy_top = (int16_t)(y - CAVE_TOP_Y);
    int16_t dy_bot = (int16_t)(CAVE_BOT_Y - y);
    uint32_t base = 2U;
    if (dy_top < 22) {
        base += (uint32_t)(22 - dy_top) / 4U;
    }
    if (dy_bot < 18) {
        base += (uint32_t)(18 - dy_bot) / 5U;
    }
    uint32_t seg = (uint32_t)y / 6U;
    uint32_t h = cave_hash(seg * 29U + (is_right ? 101U : 37U) + (uint32_t)cave_geo_seed * 5U);
    uint32_t crag = h % 3U;
    uint32_t micro = cave_hash((uint32_t)y + (is_right ? 73U : 11U) + (uint32_t)cave_geo_seed) & 1U;
    uint32_t total = base + crag + micro;
    return (int16_t)((total > 9U) ? 9U : total);
}

static int16_t cave_stal_center_x(uint8_t col, int16_t dy, int16_t len) {
    int16_t cx = cave_col_x[col];
    if (len < 12 || dy < 4) {
        return cx;
    }
    uint8_t seed = cave_col_seed[col];
    int16_t dir = (seed & 1U) ? 1 : -1;
    int16_t band = (int16_t)((dy * 3) / len);
    if (band == 1 && ((seed >> 1) & 1U)) {
        return (int16_t)(cx + dir);
    }
    return cx;
}

static int16_t cave_ground_surface_y_locked(uint8_t col) {
    int16_t cx = cave_col_x[col];
    int16_t floor_top = (int16_t)(CAVE_BOT_Y - cave_floor_crust(cx));
    int16_t total_h = (int16_t)(cave_rubble_h[col] + (cave_stag_len_q[col] >> 2));
    if (total_h <= 0) {
        return floor_top;
    }
    int16_t crown_y = (int16_t)(CAVE_BOT_Y - 1 - total_h);
    return (crown_y < floor_top) ? crown_y : floor_top;
}

static void cave_spawn_bat_locked(void) {
    if (cave_bat.active) {
        return;
    }
    int8_t dir = (cave_bat.next_dir < 0) ? -1 : 1;
    cave_bat.next_dir = (int8_t)(-dir);
    cave_bat.active = true;
    cave_bat.dir = dir;
    cave_bat.x = (dir > 0) ? -14 : (PROC_W + 2);
    cave_bat.tick = 0U;

    uint16_t sum_stal = 0U;
    uint16_t sum_stag = 0U;
    for (uint8_t c = 0U; c < CAVE_COLS; c++) {
        sum_stal = (uint16_t)(sum_stal + (cave_stal_len_q[c] >> 2));
        sum_stag = (uint16_t)(sum_stag + (cave_stag_len_q[c] >> 2) + cave_rubble_h[c]);
    }
    int16_t avg_stal = (int16_t)(sum_stal / CAVE_COLS);
    int16_t avg_stag = (int16_t)(sum_stag / CAVE_COLS);
    int16_t open_top = (int16_t)(CAVE_TOP_Y + 18 + avg_stal);
    if (open_top > 96) {
        open_top = 96;
    }
    int16_t open_bot = (int16_t)(CAVE_BOT_Y - 22 - avg_stag);
    if (open_bot < open_top + 14) {
        open_bot = (int16_t)(open_top + 14);
    }
    int16_t jitter = (int16_t)(cave_hash(session_keys * 17U + (uint32_t)cave_geo_seed) % 15U) - 7;
    int16_t y = (int16_t)((open_top + open_bot) / 2 + jitter);
    if (y < 38) {
        y = 38;
    } else if (y > 132) {
        y = 132;
    }
    cave_bat.y_base = y;
    cave_anim_active = true;
}

static void cave_spawn_drip_locked(uint8_t col) {
    int16_t len = (int16_t)(cave_stal_len_q[col] >> 2);
    int16_t start_y = (int16_t)(CAVE_TOP_Y + ((len > 3) ? len : 3));
    int16_t tip_x = cave_stal_center_x(col, (len > 0) ? (int16_t)(len - 1) : 0, (len > 0) ? len : 1);
    for (uint8_t i = 0U; i < CAVE_MAX_DRIPS; i++) {
        if (!cave_drips[i].active) {
            cave_drips[i].active = true;
            cave_drips[i].col = col;
            cave_drips[i].splash = 0U;
            cave_drips[i].x = tip_x;
            cave_drips[i].y_fp = (int16_t)((start_y + 1) * 16);
            cave_drips[i].vy_fp = 12;
            cave_drips[i].impact_y = cave_ground_surface_y_locked(col);
            cave_anim_active = true;
            return;
        }
    }
}

static void cave_spawn_debris_locked(int16_t x, int16_t y, int16_t vx_fp, int16_t vy_fp,
                                     uint8_t size, uint8_t life) {
    for (uint8_t i = 0U; i < CAVE_MAX_DEBRIS; i++) {
        if (!cave_debris[i].active) {
            cave_debris[i].active = true;
            cave_debris[i].size = size;
            cave_debris[i].life = life;
            cave_debris[i].x_fp = (int16_t)(x * 16);
            cave_debris[i].y_fp = (int16_t)(y * 16);
            cave_debris[i].vx_fp = vx_fp;
            cave_debris[i].vy_fp = vy_fp;
            cave_anim_active = true;
            return;
        }
    }
}

static void cave_start_break_off_locked(uint8_t col) {
    if (cave_phase != CAVE_PHASE_IDLE) {
        return;
    }
    cave_phase = CAVE_PHASE_CRACK;
    cave_break_col = col;
    cave_phase_tick = 0U;
    cave_shake_y = 0;
    cave_fall_orig_len = (uint8_t)(cave_stal_len_q[col] >> 2);
    cave_fall_len = (cave_fall_orig_len > 9U) ? (uint8_t)(cave_fall_orig_len - 3U) : 6U;
    cave_impact_y = cave_ground_surface_y_locked(col);
    cave_anim_active = true;
}

static void cave_on_key_locked(uint8_t col7, bool is_thumb, bool is_right_half) {
    cave_ensure_init_locked();

    cave_bat_key_count++;
    if (cave_bat_key_count >= CAVE_BAT_EVERY) {
        cave_bat_key_count = 0U;
        cave_spawn_bat_locked();
    }

    if (cave_phase != CAVE_PHASE_IDLE) {
        return;
    }

    if (is_thumb) {
        uint8_t start_c = is_right_half ? 3U : 0U;
        int8_t best_col = -1;
        int16_t best_score = -1;
        for (uint8_t step = 0U; step < 4U; step++) {
            uint8_t c = (uint8_t)(start_c + ((step + (uint8_t)session_keys) % 4U));
            uint16_t l = (uint16_t)(cave_stal_len_q[c] >> 2);
            if (l >= CAVE_MIN_DRIP_LEN) {
                int16_t score = (int16_t)(cave_drip_accum[c] * 16U + l);
                if (score > best_score) {
                    best_score = score;
                    best_col = (int8_t)c;
                }
            }
        }
        if (best_col < 0) {
            for (uint8_t step = 0U; step < CAVE_COLS; step++) {
                uint8_t c = (uint8_t)((step + (uint8_t)session_keys) % CAVE_COLS);
                uint16_t l = (uint16_t)(cave_stal_len_q[c] >> 2);
                if (l >= CAVE_MIN_DRIP_LEN) {
                    int16_t score = (int16_t)(cave_drip_accum[c] * 16U + l);
                    if (score > best_score) {
                        best_score = score;
                        best_col = (int8_t)c;
                    }
                }
            }
        }
        if (best_col >= 0) {
            cave_spawn_drip_locked((uint8_t)best_col);
            cave_drip_accum[best_col] = 0U;
        }
        return;
    }

    cave_stal_len_q[col7] = (uint16_t)(cave_stal_len_q[col7] + CAVE_GROWTH_Q);
    cave_drip_accum[col7]++;
    uint16_t len_px = (uint16_t)(cave_stal_len_q[col7] >> 2);
    if (cave_drip_accum[col7] >= CAVE_DRIP_EVERY && len_px >= CAVE_MIN_DRIP_LEN) {
        cave_drip_accum[col7] = 0U;
        cave_spawn_drip_locked(col7);
    }

    uint16_t ground_used = (uint16_t)((cave_stag_len_q[col7] >> 2) + cave_rubble_h[col7]);
    int16_t clearance = (int16_t)((CAVE_BOT_Y - CAVE_TOP_Y - 16) - (int16_t)ground_used);
    uint16_t max_allowed =
        (clearance > 0 && (uint16_t)clearance < CAVE_MAX_HEIGHT) ? (uint16_t)clearance : CAVE_MAX_HEIGHT;
    if (len_px >= max_allowed) {
        cave_stal_len_q[col7] = (uint16_t)(max_allowed << 2);
        cave_start_break_off_locked(col7);
    }
}

static void cave_tick_locked(void) {
    /* 1. Update swooping cave bat */
    if (cave_bat.active) {
        int16_t boost =
            (cave_phase == CAVE_PHASE_SHATTER || cave_phase == CAVE_PHASE_CASCADE) ? 2 : 0;
        cave_bat.x = (int16_t)(cave_bat.x + (int16_t)cave_bat.dir * (3 + boost));
        cave_bat.tick++;
        if ((cave_bat.dir > 0 && cave_bat.x > PROC_W + 4) ||
            (cave_bat.dir < 0 && cave_bat.x < -16)) {
            cave_bat.active = false;
        }
    }

    /* 2. Update falling droplets & 2-frame splash crowns */
    for (uint8_t i = 0U; i < CAVE_MAX_DRIPS; i++) {
        struct cave_drip *d = &cave_drips[i];
        if (!d->active) {
            continue;
        }
        if (d->splash > 0U) {
            d->splash--;
            if (d->splash == 0U) {
                d->active = false;
            }
            continue;
        }
        d->vy_fp = (int16_t)((d->vy_fp + 8 > 84) ? 84 : (d->vy_fp + 8));
        d->y_fp = (int16_t)(d->y_fp + d->vy_fp);
        int16_t py = (int16_t)(d->y_fp / 16);
        int16_t target_y = cave_ground_surface_y_locked(d->col);
        if (py >= target_y) {
            d->impact_y = target_y;
            d->y_fp = (int16_t)(target_y * 16);
            d->splash = 2U;
            if (cave_phase == CAVE_PHASE_IDLE) {
                int16_t room = (int16_t)CAVE_MAX_STAG_H - (int16_t)cave_rubble_h[d->col];
                uint16_t max_stag_q = (uint16_t)(((room > 8) ? room : 8) << 2);
                uint16_t next_q = (uint16_t)(cave_stag_len_q[d->col] + 9U);
                cave_stag_len_q[d->col] = (next_q > max_stag_q) ? max_stag_q : next_q;
            }
        }
    }

    /* 3. Update airborne rock/dust debris chunks */
    for (uint8_t i = 0U; i < CAVE_MAX_DEBRIS; i++) {
        struct cave_debris *p = &cave_debris[i];
        if (!p->active) {
            continue;
        }
        p->vy_fp = (int16_t)(p->vy_fp + 10);
        p->x_fp = (int16_t)(p->x_fp + p->vx_fp);
        p->y_fp = (int16_t)(p->y_fp + p->vy_fp);
        if (p->life > 0U) {
            p->life--;
        }
        int16_t px = (int16_t)(p->x_fp / 16);
        int16_t py = (int16_t)(p->y_fp / 16);
        if (p->life == 0U || px <= 2 || px >= PROC_W - 3 || py >= CAVE_BOT_Y - 1) {
            p->active = false;
        }
    }

    /* 4. Advance break-off & 3-fall rubble/collapse state machine */
    if (cave_phase == CAVE_PHASE_CRACK) {
        cave_phase_tick++;
        int16_t cx = cave_col_x[cave_break_col];
        if (cave_phase_tick == 1U || cave_phase_tick == 3U || cave_phase_tick == 5U) {
            uint32_t s = cave_hash((uint32_t)cave_phase_tick * 17U +
                                   (uint32_t)cave_break_col * 11U + (uint32_t)cave_geo_seed);
            cave_spawn_debris_locked((int16_t)(cx + (int16_t)(s & 3U) - 2), CAVE_TOP_Y + 4,
                                     (int16_t)((s >> 2) & 7U) - 3, 6, 1U, 10U);
        }
        if (cave_phase_tick >= 6U) {
            cave_phase = CAVE_PHASE_FALL;
            cave_phase_tick = 0U;
            cave_fall_orig_len = (uint8_t)(cave_stal_len_q[cave_break_col] >> 2);
            cave_fall_len =
                (cave_fall_orig_len > 9U) ? (uint8_t)(cave_fall_orig_len - 3U) : 6U;
            cave_fall_y_fp = (int16_t)((CAVE_TOP_Y + 4) * 16);
            cave_fall_vy_fp = 22;
            cave_stal_len_q[cave_break_col] = 3U << 2;
            for (uint8_t k = 0U; k < 4U; k++) {
                uint32_t h = cave_hash((uint32_t)k * 23U + (uint32_t)cave_break_col * 7U +
                                       (uint32_t)cave_geo_seed);
                cave_spawn_debris_locked((int16_t)(cx + (int16_t)(h % 7U) - 3), CAVE_TOP_Y + 4,
                                         (int16_t)((h >> 3) % 13U) - 6,
                                         (int16_t)(4U + (h & 7U)), 1U, 12U);
            }
        }
    } else if (cave_phase == CAVE_PHASE_FALL) {
        cave_phase_tick++;
        cave_fall_vy_fp =
            (int16_t)((cave_fall_vy_fp + 24 > 168) ? 168 : (cave_fall_vy_fp + 24));
        cave_fall_y_fp = (int16_t)(cave_fall_y_fp + cave_fall_vy_fp);
        int16_t fall_top_y = (int16_t)(cave_fall_y_fp / 16);
        int16_t fall_tip_y = (int16_t)(fall_top_y + (int16_t)cave_fall_len);
        int16_t cx = cave_col_x[cave_break_col];
        cave_impact_y = cave_ground_surface_y_locked(cave_break_col);

        if ((cave_phase_tick & 1U) == 1U) {
            uint32_t h = cave_hash((uint32_t)cave_phase_tick * 31U + (uint32_t)cave_geo_seed);
            cave_spawn_debris_locked((int16_t)(cx + (int16_t)(h % 5U) - 2), fall_top_y,
                                     (int16_t)((h >> 3) % 7U) - 3, -4, 1U, 7U);
        }

        if (fall_tip_y >= cave_impact_y) {
            cave_phase = CAVE_PHASE_SHATTER;
            cave_phase_tick = 0U;
            cave_shake_y = 1;
            cave_fallen_count++;

            uint8_t pile_add = (uint8_t)(8U + (cave_fall_orig_len / 16U));
            if (pile_add > 13U) {
                pile_add = 13U;
            }
            uint8_t crushed_stag = (uint8_t)((cave_stag_len_q[cave_break_col] >> 2) / 3U);
            uint16_t next_rubble =
                (uint16_t)cave_rubble_h[cave_break_col] + pile_add + crushed_stag;
            cave_rubble_h[cave_break_col] = (next_rubble > 18U) ? 18U : (uint8_t)next_rubble;
            cave_stag_len_q[cave_break_col] = 0U;

            for (uint8_t k = 0U; k < 18U; k++) {
                uint32_t h = cave_hash((uint32_t)k * 41U + (uint32_t)cave_break_col * 19U +
                                       (uint32_t)cave_geo_seed);
                int16_t vx = (int16_t)(((int16_t)(h % 19U) - 9) * 8);
                int16_t vy = (int16_t)(-(int16_t)(24U + ((h >> 5) % 64U)));
                uint8_t sz = (((h >> 11) % 3U) == 0U) ? 2U : 1U;
                uint8_t life = (uint8_t)(7U + ((h >> 13) % 7U));
                int16_t oy = (int16_t)(cave_impact_y - (int16_t)(k % 5U) * 3);
                if (oy < CAVE_TOP_Y + 6) {
                    oy = CAVE_TOP_Y + 6;
                }
                cave_spawn_debris_locked((int16_t)(cx + (int16_t)((h >> 2) % 7U) - 3), oy, vx, vy,
                                         sz, life);
            }
        }
    } else if (cave_phase == CAVE_PHASE_SHATTER) {
        cave_phase_tick++;
        cave_shake_y = (cave_phase_tick == 1U) ? -1 : 0;
        if (cave_fallen_count < CAVE_FALLS_TO_WIPE) {
            if (cave_phase_tick >= 5U) {
                cave_phase = CAVE_PHASE_IDLE;
                cave_phase_tick = 0U;
                cave_shake_y = 0;
                cave_stal_len_q[cave_break_col] = 2U << 2;
            }
        } else {
            if (cave_phase_tick >= 4U) {
                cave_phase = CAVE_PHASE_CASCADE;
                cave_phase_tick = 0U;
                cave_shake_y = 0;
            }
        }
    } else if (cave_phase == CAVE_PHASE_CASCADE) {
        cave_phase_tick++;
        bool any_remaining = false;
        for (uint8_t c = 0U; c < CAVE_COLS; c++) {
            uint8_t dist = (c >= cave_break_col) ? (uint8_t)(c - cave_break_col)
                                                 : (uint8_t)(cave_break_col - c);
            if (cave_phase_tick >= dist) {
                if (cave_stal_len_q[c] > 0U) {
                    uint16_t cur_px = (uint16_t)(cave_stal_len_q[c] >> 2);
                    if (cave_phase_tick == dist && cur_px >= 6U) {
                        uint32_t h = cave_hash((uint32_t)c * 29U + (uint32_t)cave_geo_seed);
                        cave_spawn_debris_locked(cave_col_x[c], (int16_t)(CAVE_TOP_Y + cur_px),
                                                 (int16_t)(((int16_t)(h % 9U) - 4) * 4), 8,
                                                 (cur_px > 24U) ? 2U : 1U, 11U);
                    }
                    uint16_t drop_q = (uint16_t)(((uint32_t)cave_stal_len_q[c] * 45U + 99U) / 100U);
                    if (drop_q < 16U) {
                        drop_q = 16U;
                    }
                    cave_stal_len_q[c] =
                        (cave_stal_len_q[c] > drop_q) ? (uint16_t)(cave_stal_len_q[c] - drop_q) : 0U;
                }
                if (cave_stag_len_q[c] > 0U) {
                    uint16_t drop_q = (uint16_t)(((uint32_t)cave_stag_len_q[c] * 45U + 99U) / 100U);
                    if (drop_q < 12U) {
                        drop_q = 12U;
                    }
                    cave_stag_len_q[c] =
                        (cave_stag_len_q[c] > drop_q) ? (uint16_t)(cave_stag_len_q[c] - drop_q) : 0U;
                }
                if (cave_rubble_h[c] > 0U) {
                    uint8_t drop_r = (uint8_t)(((uint32_t)cave_rubble_h[c] * 45U + 99U) / 100U);
                    if (drop_r < 3U) {
                        drop_r = 3U;
                    }
                    cave_rubble_h[c] =
                        (cave_rubble_h[c] > drop_r) ? (uint8_t)(cave_rubble_h[c] - drop_r) : 0U;
                }
            }
            if (cave_stal_len_q[c] > 0U || cave_stag_len_q[c] > 0U || cave_rubble_h[c] > 0U) {
                any_remaining = true;
            }
        }
        for (uint8_t i = 0U; i < CAVE_MAX_DRIPS; i++) {
            cave_drips[i].active = false;
        }
        bool debris_left = false;
        for (uint8_t i = 0U; i < CAVE_MAX_DEBRIS; i++) {
            if (cave_debris[i].active) {
                debris_left = true;
                break;
            }
        }
        if ((!any_remaining && !debris_left) || cave_phase_tick >= 22U) {
            cave_reset_all_locked(true, false);
        }
    }

    cave_anim_active = cave_has_active_motion_locked();
}

static void draw_cave_background_locked(int8_t sy) {
    if (!cave_bg_cache_valid || cave_bg_cache_seed != cave_geo_seed) {
        /* 1. Sculpted foreground side limestone cavern walls */
        for (int16_t y = CAVE_TOP_Y; y <= CAVE_BOT_Y; y++) {
            int16_t lw = cave_side_wall_w(y, false);
            int16_t rw = cave_side_wall_w(y, true);
            keylog_canvas_draw_hline(1, y, lw, true);
            keylog_canvas_draw_hline((int16_t)(PROC_W - 1 - rw), y, rw, true);
            if (lw >= 5 && (((uint32_t)y + (uint32_t)cave_geo_seed) % 7U) == 0U) {
                keylog_canvas_draw_pixel((int16_t)(2 + (y & 1)), y, false);
            }
            if (rw >= 5 && (((uint32_t)y + (uint32_t)cave_geo_seed * 3U) % 7U) == 0U) {
                keylog_canvas_draw_pixel((int16_t)(PROC_W - 3 - (y & 1)), y, false);
            }
        }

        /* 2. Recessed 2nd-layer cavern vault & jagged Bayer-stippled side shadows */
        for (int16_t y = CAVE_TOP_Y + 2; y < CAVE_BOT_Y - 2; y++) {
            int16_t dy_top = (int16_t)(y - CAVE_TOP_Y);
            int16_t dy_bot = (int16_t)(CAVE_BOT_Y - y);
            uint32_t seg = (uint32_t)y / 5U;

            uint32_t h_l = cave_hash(seg * 41U + 19U + (uint32_t)cave_geo_seed * 7U);
            uint32_t depth_l = 13U + (h_l % 7U);
            if (dy_top < 38) {
                uint32_t d = (uint32_t)(38 - dy_top);
                depth_l += (d * d) / 42U;
            }
            if (dy_bot < 26) {
                uint32_t d = (uint32_t)(26 - dy_bot);
                depth_l += (d * d) / 48U;
            }
            if (depth_l > 44U) {
                depth_l = 44U;
            }

            uint32_t h_r = cave_hash(seg * 53U + 89U + (uint32_t)cave_geo_seed * 11U);
            uint32_t depth_r = 13U + (h_r % 7U);
            if (dy_top < 36) {
                uint32_t d = (uint32_t)(36 - dy_top);
                depth_r += (d * d) / 44U;
            }
            if (dy_bot < 28) {
                uint32_t d = (uint32_t)(28 - dy_bot);
                depth_r += (d * d) / 46U;
            }
            if (depth_r > 42U) {
                depth_r = 42U;
            }

            for (int16_t x = 3; x < (int16_t)depth_l; x++) {
                int16_t edge_dist = (int16_t)((int16_t)depth_l - x);
                if (edge_dist <= 2) {
                    if ((((x + y) & 1) == 0) && ((y & 1) == 0)) {
                        keylog_canvas_draw_pixel(x, y, true);
                    }
                } else if (edge_dist <= 9) {
                    if (((y & 3) == 0 && (x & 3) == 0) || ((y & 3) == 2 && (x & 3) == 2)) {
                        keylog_canvas_draw_pixel(x, y, true);
                    }
                } else {
                    if (((x & 1) == 0) && ((y & 1) == 0)) {
                        keylog_canvas_draw_pixel(x, y, true);
                    }
                }
            }

            int16_t right_edge = (int16_t)(PROC_W - 1 - (int16_t)depth_r);
            for (int16_t x = PROC_W - 4; x >= right_edge; x--) {
                int16_t edge_dist = (int16_t)(x - right_edge);
                if (edge_dist <= 2) {
                    if ((((x + y) & 1) == 0) && ((y & 1) == 0)) {
                        keylog_canvas_draw_pixel(x, y, true);
                    }
                } else if (edge_dist <= 9) {
                    if (((y & 3) == 0 && (x & 3) == 0) || ((y & 3) == 2 && (x & 3) == 2)) {
                        keylog_canvas_draw_pixel(x, y, true);
                    }
                } else {
                    if (((x & 1) == 0) && ((y & 1) == 0)) {
                        keylog_canvas_draw_pixel(x, y, true);
                    }
                }
            }
        }

        /* 3. Recessed upper ceiling cavern shadow band */
        for (int16_t x = 22; x < PROC_W - 22; x++) {
            uint32_t h_c = cave_hash(((uint32_t)x >> 3) * 31U + (uint32_t)cave_geo_seed * 13U);
            int16_t band_depth =
                (int16_t)(8U + (h_c % 7U) + (((uint32_t)x % 17U < 6U) ? 2U : 0U));
            for (int16_t dy = 3; dy < band_depth; dy++) {
                int16_t y = (int16_t)(CAVE_TOP_Y + dy);
                if (((y & 3) == 0 && (x & 3) == 0) || ((y & 3) == 2 && (x & 3) == 2)) {
                    keylog_canvas_draw_pixel(x, y, true);
                }
            }
        }

        /* 4. Distant background ghost stalactite silhouettes */
        static const int16_t ghost_cols[2][2] = {{42, 24}, {102, 20}};
        for (uint8_t g = 0U; g < 2U; g++) {
            int16_t gx = ghost_cols[g][0];
            int16_t glen = ghost_cols[g][1];
            for (int16_t dy = 0; dy < glen; dy++) {
                int16_t y = (int16_t)(CAVE_TOP_Y + 4 + dy);
                int16_t hw = (int16_t)((3 * (glen - dy)) / glen);
                for (int16_t dx = (int16_t)(-hw); dx <= hw; dx++) {
                    int16_t px = (int16_t)(gx + dx);
                    if (((y & 3) == 0 && (px & 3) == 0) || ((y & 3) == 2 && (px & 3) == 2)) {
                        keylog_canvas_draw_pixel(px, y, true);
                    }
                }
            }
        }

        /* 5. Organic vaulted ceiling crust (static per cave_geo_seed) */
        for (int16_t x = 1; x < PROC_W - 1; x++) {
            int16_t depth = cave_ceil_crust(x);
            keylog_canvas_draw_vline(x, CAVE_TOP_Y, depth, true);
            if (depth >= 4 && (((uint32_t)x + (uint32_t)cave_geo_seed) % 7U) == 0U) {
                keylog_canvas_draw_pixel(x, CAVE_TOP_Y + 1, false);
            }
            if (depth >= 7 && (((uint32_t)x + (uint32_t)cave_geo_seed * 2U) % 6U) == 0U) {
                keylog_canvas_draw_pixel(x, CAVE_TOP_Y + 4, false);
            }
        }

        /* Snapshot rendered static cavern layer (walls + shadows + ghosts + ceiling) */
        keylog_canvas_save_rows_1bit(cave_bg_cache, CAVE_TOP_Y, CAVE_BG_ROWS);
        cave_bg_cache_seed = cave_geo_seed;
        cave_bg_cache_valid = true;
    } else {
        /* Fast blit of cached static cavern background (<10 us vs ~21k hash loops) */
        keylog_canvas_restore_rows_1bit(cave_bg_cache, CAVE_TOP_Y, CAVE_BG_ROWS);
    }

    /* 6. Damp subterranean water puddle glints (follow floor shake_y) */
    static const int16_t puddles[4][2] = {{18, 11}, {58, 13}, {96, 12}, {116, 8}};
    int16_t py = (int16_t)(CAVE_BOT_Y - 4 + sy);
    for (uint8_t i = 0U; i < 4U; i++) {
        int16_t px = puddles[i][0];
        int16_t plen = puddles[i][1];
        for (int16_t dx = 0; dx < plen; dx = (int16_t)(dx + 4)) {
            keylog_canvas_draw_pixel((int16_t)(px + dx), py, true);
            if (dx + 1 < plen) {
                keylog_canvas_draw_pixel((int16_t)(px + dx + 1), py, true);
            }
        }
    }
}

static void draw_cave_stalactite_locked(uint8_t col, int16_t orig_len, int16_t y_origin,
                                        int16_t dy_start, int16_t x_shift, bool show_bead) {
    if (orig_len <= 0) {
        return;
    }
    uint8_t seed = cave_col_seed[col];
    uint32_t base_hw = (orig_len < 6) ? 2U : (3U + (uint32_t)orig_len / 14U);
    if (base_hw > 8U) {
        base_hw = 8U;
    }
    uint32_t den = (orig_len > 1) ? (uint32_t)(orig_len - 1) : 1U;
    uint32_t den2 = den * den;

    for (int16_t dy = dy_start; dy < orig_len; dy++) {
        int16_t py = (int16_t)(y_origin + (dy - dy_start));
        if (py < CAVE_TOP_Y || py >= CAVE_BOT_Y) {
            continue;
        }
        int16_t cx = (int16_t)(cave_stal_center_x(col, dy, orig_len) + x_shift);
        uint32_t num = (uint32_t)(orig_len - 1 - dy);
        uint32_t hw = (base_hw * (55U * num * den + 45U * num * num) + 50U * den2) / (100U * den2);

        if (dy == 0) {
            hw = (hw + 2U > 9U) ? 9U : (hw + 2U);
        } else if (dy == 1) {
            hw = (hw + 1U > 9U) ? 9U : (hw + 1U);
        }

        int16_t left_w = (int16_t)hw;
        int16_t right_w = (int16_t)hw;
        if (dy >= 2 && dy < orig_len - 2 && hw >= 1U) {
            uint32_t seg = ((uint32_t)dy + (seed & 3U)) / 4U;
            uint32_t h = cave_hash((uint32_t)seed * 37U + seg * 13U);
            if ((h & 3U) == 0U && left_w < 9) {
                left_w++;
            }
            if (((h >> 2) & 3U) == 0U && right_w < 9) {
                right_w++;
            }
            if (((h >> 4) & 7U) == 0U && left_w > 1) {
                left_w--;
            }
        }

        if (dy == orig_len - 1) {
            left_w = 0;
            right_w = 0;
        } else if (dy == orig_len - 2 && orig_len >= 4) {
            if (left_w > 1) {
                left_w = 1;
            }
            int16_t rcap = (int16_t)(seed & 1U);
            if (right_w > rcap) {
                right_w = rcap;
            }
        }

        int16_t x0 = (int16_t)(cx - left_w);
        int16_t x1 = (int16_t)(cx + right_w);
        if (x0 < 1) {
            x0 = 1;
        }
        if (x1 > PROC_W - 2) {
            x1 = PROC_W - 2;
        }
        keylog_canvas_draw_hline(x0, py, (int16_t)(x1 - x0 + 1), true);

        if ((x1 - x0) >= 4 && dy >= 2 && dy < orig_len - 3) {
            uint32_t phase = ((uint32_t)dy + seed) % 5U;
            if (phase == 0U || phase == 1U) {
                keylog_canvas_draw_pixel((int16_t)(x0 + 1), py, false);
            }
            if ((x1 - x0) >= 9 && (((uint32_t)dy + (uint32_t)seed * 2U) % 7U) == 0U) {
                keylog_canvas_draw_pixel((int16_t)(x1 - 2), py, false);
            }
        }
    }

    if (show_bead && orig_len >= (int16_t)CAVE_MIN_DRIP_LEN && cave_phase == CAVE_PHASE_IDLE) {
        if ((uint16_t)cave_drip_accum[col] * 3U >= CAVE_DRIP_EVERY * 2U) {
            int16_t tip_x = (int16_t)(cave_stal_center_x(col, (int16_t)(orig_len - 1), orig_len) +
                                      x_shift);
            int16_t tip_y = (int16_t)(y_origin + (orig_len - dy_start));
            if (tip_y >= CAVE_TOP_Y && tip_y < CAVE_BOT_Y - 1) {
                keylog_canvas_draw_pixel(tip_x, tip_y, true);
            }
        }
    }
}

static void draw_cave_rubble_pile_locked(uint8_t col, uint8_t height, int8_t y_shift) {
    if (height == 0U) {
        return;
    }
    int16_t cx = cave_col_x[col];
    uint8_t seed = (uint8_t)(cave_col_seed[col] ^ 0xA5U);
    int16_t half_span = (int16_t)(7U + ((uint16_t)height * 3U) / 4U);
    if (half_span > 16) {
        half_span = 16;
    }
    int16_t base_y = (int16_t)(CAVE_BOT_Y - 1 + y_shift);

    for (int16_t dx = (int16_t)(-half_span); dx <= half_span; dx++) {
        int16_t px = (int16_t)(cx + dx);
        if (px <= 1 || px >= PROC_W - 2) {
            continue;
        }
        int16_t adx = (dx < 0) ? (int16_t)(-dx) : dx;
        int16_t slope_h = (int16_t)(((int16_t)height * (half_span - adx)) / half_span);
        uint32_t h = cave_hash((uint32_t)seed * 19U + (uint32_t)(dx + 32) * 7U);
        int16_t jag = (adx < half_span - 2) ? ((int16_t)(h % 5U) - 2) : 0;
        int16_t col_h = (int16_t)(slope_h + jag);
        if (col_h < 1) {
            col_h = 1;
        }
        int16_t top_y = (int16_t)(base_y - col_h + 1);
        if (top_y < CAVE_TOP_Y + 4) {
            top_y = CAVE_TOP_Y + 4;
        }
        keylog_canvas_draw_vline(px, top_y, (int16_t)(base_y - top_y + 1), true);

        /* Organic non-repeating rubble chunk seams (no regular grid/modulo stripes) */
        for (int16_t py = (int16_t)(top_y + 2); py < base_y - 1; py++) {
            uint32_t ch = cave_hash((uint32_t)px * 37U + (uint32_t)py * 101U + (uint32_t)seed);
            if ((ch & 31U) < 3U) {
                keylog_canvas_draw_pixel(px, py, false);
                if ((ch & 64U) != 0U && px + 1 < PROC_W - 2) {
                    keylog_canvas_draw_pixel((int16_t)(px + 1), py, false);
                }
            }
        }
    }

    int16_t chip_offsets[4] = {(int16_t)(-half_span - 3), (int16_t)(-half_span - 1),
                               (int16_t)(half_span + 1), (int16_t)(half_span + 3)};
    for (uint8_t i = 0U; i < 4U; i++) {
        int16_t px = (int16_t)(cx + chip_offsets[i]);
        if (px <= 2 || px >= PROC_W - 3) {
            continue;
        }
        int16_t py = (int16_t)(CAVE_BOT_Y - cave_floor_crust(px) + y_shift);
        if (py > CAVE_TOP_Y + 4 && py < CAVE_BOT_Y) {
            if (i == 1U || i == 2U) {
                keylog_canvas_fill_rect(px, (int16_t)(py - 1), 2, 2, true);
            } else {
                keylog_canvas_draw_pixel(px, py, true);
            }
        }
    }
}

static void draw_cave_stalagmite_locked(uint8_t col, int16_t len, int8_t y_shift) {
    if (len <= 0) {
        return;
    }
    int16_t cx = cave_col_x[col];
    uint8_t seed = (uint8_t)(cave_col_seed[col] ^ 0x5AU);
    uint8_t rh = cave_rubble_h[col];
    int16_t total_h = (int16_t)((int16_t)rh + len);

    uint32_t base_hw;
    if (rh > 0U) {
        uint32_t rubble_span = 7U + ((uint32_t)rh * 3U) / 4U;
        if (rubble_span > 16U) {
            rubble_span = 16U;
        }
        base_hw = (rubble_span * 3U) / 4U;
        if (base_hw < 5U) {
            base_hw = 5U;
        } else if (base_hw > 11U) {
            base_hw = 11U;
        }
    } else {
        base_hw = (len < 5) ? 2U : (3U + (uint32_t)len / 11U);
        if (base_hw > 8U) {
            base_hw = 8U;
        }
    }

    uint32_t den = (total_h > 1) ? (uint32_t)(total_h - 1) : 1U;
    uint32_t den2 = den * den;
    int16_t base_y = (int16_t)(CAVE_BOT_Y - 1 + y_shift);

    for (int16_t dy = 0; dy < total_h; dy++) {
        int16_t py = (int16_t)(base_y - dy);
        if (py < CAVE_TOP_Y || py >= CAVE_BOT_Y) {
            continue;
        }
        uint32_t num = (uint32_t)(total_h - 1 - dy);
        uint32_t hw;
        if (rh > 0U) {
            hw = (base_hw * (125U * num * den - 25U * num * num) + 50U * den2) / (100U * den2);
        } else {
            hw = (base_hw * (140U * num * den - 40U * num * num) + 50U * den2) / (100U * den2);
        }
        if (dy == 0 && rh == 0U && hw < 9U) {
            hw++;
        }

        int16_t left_w = (int16_t)hw;
        int16_t right_w = (int16_t)hw;
        if (dy >= 1 && dy < total_h - 2 && hw >= 1U) {
            uint32_t seg = ((uint32_t)dy + (seed & 3U)) / 4U;
            uint32_t h = cave_hash((uint32_t)seed * 43U + seg * 17U);
            if ((h & 3U) == 0U && left_w < 12) {
                left_w++;
            }
            if (((h >> 2) & 3U) == 0U && right_w < 12) {
                right_w++;
            }
        }

        if (dy == total_h - 1) {
            left_w = (total_h >= 6) ? 1 : 0;
            right_w = (total_h >= 12) ? 1 : 0;
        }

        int16_t x0 = (int16_t)(cx - left_w);
        int16_t x1 = (int16_t)(cx + right_w);
        if (x0 < 1) {
            x0 = 1;
        }
        if (x1 > PROC_W - 2) {
            x1 = PROC_W - 2;
        }
        keylog_canvas_draw_hline(x0, py, (int16_t)(x1 - x0 + 1), true);

        if (rh > 0U && dy < (int16_t)rh - 1) {
            uint8_t rseed = (uint8_t)(cave_col_seed[col] ^ 0xA5U);
            for (int16_t px = (int16_t)(x0 + 1); px < x1; px++) {
                uint32_t ch = cave_hash((uint32_t)px * 37U + (uint32_t)py * 101U + (uint32_t)rseed);
                if ((ch & 31U) < 3U) {
                    keylog_canvas_draw_pixel(px, py, false);
                    if ((ch & 64U) != 0U && px + 1 < x1) {
                        keylog_canvas_draw_pixel((int16_t)(px + 1), py, false);
                    }
                }
            }
        } else if ((x1 - x0) >= 4 && dy >= 2 && dy < total_h - 2 &&
                   (((uint32_t)dy + seed) % 4U) == 0U) {
            keylog_canvas_draw_pixel((int16_t)(x0 + 1), py, false);
        }
    }
}

static void draw_cave_bat_locked(void) {
    if (!cave_bat.active) {
        return;
    }
    uint8_t pose_idx = cave_bat_cycle[(cave_bat.tick >> 1) & 3U];
    const uint16_t *sprite = cave_bat_sprites[pose_idx];
    int16_t bx = cave_bat.x;
    int16_t by = (int16_t)(cave_bat.y_base + cave_bat_swoop_dy[cave_bat.tick & 7U]);

    /* Pass 1: tight 1px background halo around lit bat pixels for rock contrast */
    for (int16_t r = 0; r < 7; r++) {
        uint16_t bits = sprite[r];
        if (bits == 0U) {
            continue;
        }
        for (int16_t c = 0; c < 13; c++) {
            if (bits & (uint16_t)(0x1000U >> c)) {
                int16_t px = (int16_t)(bx + c);
                int16_t py = (int16_t)(by + r);
                if (px >= 1 && px < PROC_W - 1) {
                    if (py - 1 >= CAVE_TOP_Y && py - 1 < CAVE_BOT_Y) {
                        keylog_canvas_draw_pixel(px, (int16_t)(py - 1), false);
                    }
                    if (py + 1 >= CAVE_TOP_Y && py + 1 < CAVE_BOT_Y) {
                        keylog_canvas_draw_pixel(px, (int16_t)(py + 1), false);
                    }
                }
                if (py >= CAVE_TOP_Y && py < CAVE_BOT_Y) {
                    if (px - 1 >= 1 && px - 1 < PROC_W - 1) {
                        keylog_canvas_draw_pixel((int16_t)(px - 1), py, false);
                    }
                    if (px + 1 >= 1 && px + 1 < PROC_W - 1) {
                        keylog_canvas_draw_pixel((int16_t)(px + 1), py, false);
                    }
                }
            }
        }
    }

    /* Pass 2: crisp foreground bat silhouette */
    for (int16_t r = 0; r < 7; r++) {
        uint16_t bits = sprite[r];
        if (bits == 0U) {
            continue;
        }
        for (int16_t c = 0; c < 13; c++) {
            if (bits & (uint16_t)(0x1000U >> c)) {
                int16_t px = (int16_t)(bx + c);
                int16_t py = (int16_t)(by + r);
                if (px >= 1 && px < PROC_W - 1 && py >= CAVE_TOP_Y && py < CAVE_BOT_Y) {
                    keylog_canvas_draw_pixel(px, py, true);
                }
            }
        }
    }
}

static void render_cave_formations_locked(void) {
    cave_ensure_init_locked();
    keylog_canvas_draw_rect(0, 0, PROC_W, PROC_H, true);

    /* Protected minimal status HUD (y=0..16, never obscured by cave formations) */
    draw_bt_dots(4, 7, cached_bt_idx, cached_bt_conn, 4);

    char lbuf[10];
    char rbuf[8];
    snprintf(lbuf, sizeof(lbuf), "L%u%s", cached_bat_l, cached_chg_l ? "+" : "");
    snprintf(rbuf, sizeof(rbuf), "R%u", cached_bat_r);
    draw_text_5x7(lbuf, 36, 5, true);
    draw_text_5x7(rbuf, (int16_t)(36 + (int16_t)strlen(lbuf) * 6 + 3), 5, true);

    const char *lname = get_layer_full_name(cached_layer);
    int16_t ltext_w = (int16_t)(strlen(lname) * 6U - 1U);
    int16_t bw = (int16_t)(ltext_w + 6);
    int16_t bx = (int16_t)(PROC_W - 3 - bw);
    keylog_canvas_fill_rect(bx, 3, bw, 11, true);
    draw_text_5x7(lname, (int16_t)(bx + 3), 5, false);
    keylog_canvas_draw_hline(1, 16, PROC_W - 2, true);

    /* Cave chamber (x=1..142, y=17..166): static walls/shadows/ceiling blitted from cache */
    int8_t sy = cave_shake_y;
    draw_cave_background_locked(sy);

    /* Organic floor crust */
    for (int16_t x = 1; x < PROC_W - 1; x++) {
        int16_t depth = cave_floor_crust(x);
        int16_t y_top = (int16_t)(CAVE_BOT_Y - depth + 1 + sy);
        if (y_top > CAVE_BOT_Y) {
            y_top = CAVE_BOT_Y;
        }
        int16_t h = (int16_t)(CAVE_BOT_Y - y_top + 1);
        if (h > 0) {
            keylog_canvas_draw_vline(x, y_top, h, true);
        }
        if (depth >= 4 && (((uint32_t)x + (uint32_t)cave_geo_seed * 3U) % 9U) == 0U) {
            keylog_canvas_draw_pixel(x, CAVE_BOT_Y - 1, false);
        }
    }

    /* 7 column-mapped stalactites */
    static const int8_t wobble_table[7] = {0, -1, 1, -1, 1, -1, 0};
    for (uint8_t c = 0U; c < CAVE_COLS; c++) {
        int16_t len_px = (int16_t)(cave_stal_len_q[c] >> 2);
        if (len_px <= 0) {
            continue;
        }
        if (cave_phase == CAVE_PHASE_CRACK && c == cave_break_col) {
            draw_cave_stalactite_locked(c, (len_px < 3) ? len_px : 3, CAVE_TOP_Y, 0, 0, false);
            uint8_t wt_idx = (cave_phase_tick < 7U) ? cave_phase_tick : 6U;
            draw_cave_stalactite_locked(c, len_px, CAVE_TOP_Y + 3, 3, wobble_table[wt_idx], false);
            int16_t cx = cave_col_x[c];
            int16_t crack_w = (int16_t)(4 + len_px / 14);
            if (crack_w > 9) {
                crack_w = 9;
            }
            int16_t widen = (cave_phase_tick >= 4U) ? 2 : 1;
            for (int16_t dx = (int16_t)(-crack_w); dx <= crack_w; dx++) {
                int16_t px = (int16_t)(cx + dx);
                int16_t cy = (int16_t)(CAVE_TOP_Y + 3 +
                                       ((((uint32_t)(dx + 16) + cave_col_seed[c]) & 1U) ? 0 : 1));
                for (int16_t k = 0; k < widen; k++) {
                    keylog_canvas_draw_pixel(px, (int16_t)(cy + k), false);
                }
            }
        } else {
            draw_cave_stalactite_locked(c, len_px, CAVE_TOP_Y, 0, 0, true);
        }
    }

    /* Detached falling stalactite */
    if (cave_phase == CAVE_PHASE_FALL) {
        int16_t fall_top_y = (int16_t)(cave_fall_y_fp / 16);
        draw_cave_stalactite_locked(cave_break_col, (int16_t)cave_fall_orig_len, fall_top_y, 3, 0,
                                    false);
        int16_t cx = cave_col_x[cave_break_col];
        keylog_canvas_draw_pixel((int16_t)(cx - 2), fall_top_y, false);
        keylog_canvas_draw_pixel((int16_t)(cx + 1), fall_top_y, false);
    }

    /* Persistent rubble piles (Falls #1 and #2 stay on floor until Fall #3 wipes cave) */
    for (uint8_t c = 0U; c < CAVE_COLS; c++) {
        if (cave_rubble_h[c] > 0U) {
            draw_cave_rubble_pile_locked(c, cave_rubble_h[c], sy);
        }
    }

    /* 7 column-mapped stalagmites (seamless wide foundation if rubble pile exists in column) */
    for (uint8_t c = 0U; c < CAVE_COLS; c++) {
        int16_t len_px = (int16_t)(cave_stag_len_q[c] >> 2);
        if (len_px > 0) {
            draw_cave_stalagmite_locked(c, len_px, sy);
        }
    }

    /* Impact shatter shockwave arc */
    if (cave_phase == CAVE_PHASE_SHATTER && cave_phase_tick <= 2U) {
        int16_t cx = cave_col_x[cave_break_col];
        int16_t iy = (cave_impact_y > CAVE_BOT_Y - 2) ? (CAVE_BOT_Y - 2) : cave_impact_y;
        int16_t rad = (int16_t)(5 + (int16_t)cave_phase_tick * 6);
        for (int16_t dx = (int16_t)(-rad); dx <= rad; dx = (int16_t)(dx + 2)) {
            int16_t px = (int16_t)(cx + dx);
            if (px <= 1 || px >= PROC_W - 2) {
                continue;
            }
            int16_t adx = (dx < 0) ? (int16_t)(-dx) : dx;
            int16_t arc_h = (int16_t)((rad - adx) / 2);
            int16_t py = (int16_t)(iy - arc_h);
            if (py < CAVE_TOP_Y + 1) {
                py = CAVE_TOP_Y + 1;
            }
            keylog_canvas_draw_pixel(px, py, true);
        }
        if (cave_phase_tick == 0U) {
            int16_t lx = (cx - 9 < 2) ? 2 : (int16_t)(cx - 9);
            int16_t ty = (iy - 7 < CAVE_TOP_Y + 1) ? (CAVE_TOP_Y + 1) : (int16_t)(iy - 7);
            keylog_canvas_draw_hline(lx, (int16_t)(iy - 1), 19, true);
            keylog_canvas_draw_vline(cx, ty, (int16_t)(iy - ty), true);
        }
    }

    /* Falling symmetric droplets & 2-frame splash crowns */
    for (uint8_t i = 0U; i < CAVE_MAX_DRIPS; i++) {
        const struct cave_drip *d = &cave_drips[i];
        if (!d->active) {
            continue;
        }
        if (d->splash > 0U) {
            int16_t ix = d->x;
            int16_t iy = d->impact_y;
            if (d->splash == 2U) {
                keylog_canvas_draw_pixel((int16_t)(ix - 2), (int16_t)(iy - 1), true);
                keylog_canvas_draw_pixel((int16_t)(ix + 2), (int16_t)(iy - 1), true);
                keylog_canvas_draw_pixel((int16_t)(ix - 1), (int16_t)(iy - 2), true);
                keylog_canvas_draw_pixel((int16_t)(ix + 1), (int16_t)(iy - 2), true);
            } else {
                keylog_canvas_draw_pixel((int16_t)(ix - 3), (int16_t)(iy - 2), true);
                keylog_canvas_draw_pixel((int16_t)(ix + 3), (int16_t)(iy - 2), true);
            }
        } else {
            int16_t py = (int16_t)(d->y_fp / 16);
            if (py >= CAVE_TOP_Y && py < CAVE_BOT_Y - 1) {
                if (d->vy_fp >= 40) {
                    keylog_canvas_draw_pixel(d->x, (int16_t)(py - 2), true);
                    keylog_canvas_draw_pixel(d->x, (int16_t)(py - 1), true);
                    keylog_canvas_draw_pixel(d->x, py, true);
                } else {
                    keylog_canvas_fill_rect(d->x, (int16_t)(py - 1), 2, 2, true);
                }
            }
        }
    }

    /* Airborne rock/dust debris chunks */
    for (uint8_t i = 0U; i < CAVE_MAX_DEBRIS; i++) {
        const struct cave_debris *p = &cave_debris[i];
        if (!p->active) {
            continue;
        }
        int16_t px = (int16_t)(p->x_fp / 16);
        int16_t py = (int16_t)(p->y_fp / 16);
        if (px >= 1 && px < PROC_W - 1 && py >= CAVE_TOP_Y && py < CAVE_BOT_Y) {
            if (p->size == 2U) {
                keylog_canvas_fill_rect(px, py, 2, 2, true);
            } else {
                keylog_canvas_draw_pixel(px, py, true);
            }
        }
    }

    /* Swooping cave bat */
    draw_cave_bat_locked();

    /* Subtle PAUSE indicator only when Mouse layer pauses active animation */
    if (cached_layer == 4U && cave_anim_active) {
        keylog_canvas_fill_rect(PROC_W - 41, PROC_H - 12, 39, 10, false);
        keylog_canvas_draw_rect(PROC_W - 41, PROC_H - 12, 39, 10, true);
        draw_text_5x7("PAUSE", PROC_W - 36, PROC_H - 10, true);
    }
}
#endif /* SCREEN_ENABLE_CAVE_FORMATIONS */

/* ---------------------------------------------------------------------------
 * Master render + event-driven timer orchestration (Display Work Queue)
 * --------------------------------------------------------------------------- */
static void proc_render_active_locked(void) {
    if (active_canvas == NULL || active_mode >= PROC_MODE_COUNT) {
        return;
    }

    /*
     * On Sharp MIP (sharp,ls0xx) under LV_COLOR_DEPTH_1:
     *   dark_mode=true  -> palette[0]=lv_color_black() (physical Light/silver bg),
     *                      palette[1]=lv_color_white() (physical Dark ink).
     *   falling_sand stays locked to physical Light mode (dark grains on light bg).
     */
    bool effective_dark =
        (active_mode == PROC_MODE_FALLING_SAND) ? true : proc_dark_mode;

    keylog_canvas_clear(active_canvas, effective_dark);

    switch (active_mode) {
#ifdef SCREEN_ENABLE_SEISMOGRAPH
    case PROC_MODE_SEISMOGRAPH:
        render_seismograph_locked();
        break;
#endif
#ifdef SCREEN_ENABLE_ODOMETER_WPM
    case PROC_MODE_ODOMETER_WPM:
        render_odometer_wpm_locked();
        break;
#endif
#ifdef SCREEN_ENABLE_FALLING_SAND
    case PROC_MODE_FALLING_SAND:
        render_falling_sand_locked();
        break;
#endif
#ifdef SCREEN_ENABLE_HEATMAP_36
    case PROC_MODE_HEATMAP_36:
        render_heatmap_36_locked();
        break;
#endif
#ifdef SCREEN_ENABLE_CAVE_FORMATIONS
    case PROC_MODE_CAVE_FORMATIONS:
        render_cave_formations_locked();
        break;
#endif
    default:
        break;
    }

    lv_obj_invalidate(active_canvas);
}

static void proc_cancel_all_timers(void) {
#ifdef SCREEN_ENABLE_SEISMOGRAPH
    k_work_cancel_delayable(&seismo_tick_work);
#endif
#ifdef SCREEN_ENABLE_ODOMETER_WPM
    k_work_cancel_delayable(&odo_roll_work);
    k_work_cancel_delayable(&wpm_sec_work);
#endif
#ifdef SCREEN_ENABLE_FALLING_SAND
    k_work_cancel_delayable(&sand_tick_work);
#endif
#ifdef SCREEN_ENABLE_CAVE_FORMATIONS
    k_work_cancel_delayable(&cave_tick_work);
    cave_last_tick_ms = 0;
#endif
}

static void proc_sync_timers_locked(void) {
    if (!zmk_display_is_initialized() || proc_paused || active_canvas == NULL) {
        proc_cancel_all_timers();
        return;
    }

#ifdef SCREEN_ENABLE_SEISMOGRAPH
    if (active_mode == PROC_MODE_SEISMOGRAPH && seismo_active) {
        k_work_schedule_for_queue(zmk_display_work_q(), &seismo_tick_work,
                                  K_MSEC(SEISMO_TICK_MS));
    } else {
        k_work_cancel_delayable(&seismo_tick_work);
    }
#endif

#ifdef SCREEN_ENABLE_ODOMETER_WPM
    if (active_mode == PROC_MODE_ODOMETER_WPM && odo_roll_active) {
        k_work_schedule_for_queue(zmk_display_work_q(), &odo_roll_work, K_MSEC(ODO_ROLL_TICK_MS));
    } else {
        k_work_cancel_delayable(&odo_roll_work);
    }
    if (wpm_timer_active) {
        k_work_schedule_for_queue(zmk_display_work_q(), &wpm_sec_work, K_MSEC(WPM_BUCKET_TICK_MS));
    } else {
        k_work_cancel_delayable(&wpm_sec_work);
    }
#endif

#ifdef SCREEN_ENABLE_FALLING_SAND
    if (active_mode == PROC_MODE_FALLING_SAND && (sand_active || sand_wind_frames > 0U)) {
        k_work_schedule_for_queue(zmk_display_work_q(), &sand_tick_work, K_MSEC(SAND_TICK_MS));
    } else {
        k_work_cancel_delayable(&sand_tick_work);
    }
#endif

#ifdef SCREEN_ENABLE_CAVE_FORMATIONS
    if (active_mode == PROC_MODE_CAVE_FORMATIONS && cave_anim_active) {
        if (cave_last_tick_ms == 0) {
            cave_last_tick_ms = k_uptime_get();
        }
        k_work_schedule_for_queue(zmk_display_work_q(), &cave_tick_work, K_MSEC(CAVE_TICK_MS));
    } else {
        k_work_cancel_delayable(&cave_tick_work);
        cave_last_tick_ms = 0;
    }
#endif
}

static void proc_redraw_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    k_mutex_lock(&proc_mutex, K_FOREVER);
    if (active_canvas != NULL && active_mode < PROC_MODE_COUNT) {
        proc_render_active_locked();
        proc_sync_timers_locked();
    }
    k_mutex_unlock(&proc_mutex);
}

#ifdef SCREEN_ENABLE_SEISMOGRAPH
static void seismo_tick_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    k_mutex_lock(&proc_mutex, K_FOREVER);
    if (active_mode == PROC_MODE_SEISMOGRAPH && !proc_paused && seismo_active) {
        seismo_tick_locked();
        proc_render_active_locked();
        if (seismo_active && zmk_display_is_initialized()) {
            k_work_reschedule_for_queue(zmk_display_work_q(), &seismo_tick_work,
                                        K_MSEC(SEISMO_TICK_MS));
        }
    }
    k_mutex_unlock(&proc_mutex);
}
#endif

#ifdef SCREEN_ENABLE_ODOMETER_WPM
static void odo_roll_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    k_mutex_lock(&proc_mutex, K_FOREVER);
    if (active_mode == PROC_MODE_ODOMETER_WPM && !proc_paused && odo_roll_active) {
        bool any = false;
        for (uint8_t i = 0U; i < ODO_DIGITS; i++) {
            if (odo_roll[i] > 0U) {
                odo_roll[i]--;
                if (odo_roll[i] > 0U) {
                    any = true;
                }
            }
        }
        odo_roll_active = any;
        proc_render_active_locked();
        if (odo_roll_active && zmk_display_is_initialized()) {
            k_work_reschedule_for_queue(zmk_display_work_q(), &odo_roll_work,
                                        K_MSEC(ODO_ROLL_TICK_MS));
        }
    }
    k_mutex_unlock(&proc_mutex);
}

static void wpm_sec_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    k_mutex_lock(&proc_mutex, K_FOREVER);
    if (!proc_paused && wpm_timer_active) {
        wpm_prune_and_compute_locked(k_uptime_get());
        memmove(&wpm_buckets[0], &wpm_buckets[1], WPM_BUCKETS - 1U);
        wpm_buckets[WPM_BUCKETS - 1U] = current_wpm;
        if (current_wpm == 0U && wpm_ring_count == 0U) {
            wpm_timer_active = false;
        }
        if (active_mode == PROC_MODE_ODOMETER_WPM) {
            proc_render_active_locked();
        }
        if (wpm_timer_active && zmk_display_is_initialized()) {
            k_work_reschedule_for_queue(zmk_display_work_q(), &wpm_sec_work,
                                        K_MSEC(WPM_BUCKET_TICK_MS));
        }
    }
    k_mutex_unlock(&proc_mutex);
}
#endif

#ifdef SCREEN_ENABLE_FALLING_SAND
static void sand_tick_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    k_mutex_lock(&proc_mutex, K_FOREVER);
    if (active_mode == PROC_MODE_FALLING_SAND && !proc_paused &&
        (sand_active || sand_wind_frames > 0U)) {
        sand_tick_locked();
        proc_render_active_locked();
        if ((sand_active || sand_wind_frames > 0U) && zmk_display_is_initialized()) {
            k_work_reschedule_for_queue(zmk_display_work_q(), &sand_tick_work,
                                        K_MSEC(SAND_TICK_MS));
        }
    }
    k_mutex_unlock(&proc_mutex);
}
#endif

#ifdef SCREEN_ENABLE_CAVE_FORMATIONS
static void cave_tick_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    k_mutex_lock(&proc_mutex, K_FOREVER);
    if (active_mode == PROC_MODE_CAVE_FORMATIONS && !proc_paused && cave_anim_active) {
        int64_t now_ms = k_uptime_get();
        uint8_t steps = 1U;
        if (cave_last_tick_ms > 0) {
            int64_t elapsed = now_ms - cave_last_tick_ms;
            if (elapsed >= (int64_t)CAVE_TICK_MS) {
                int64_t calc = elapsed / (int64_t)CAVE_TICK_MS;
                steps = (calc > 3) ? 3U : (uint8_t)calc;
                cave_last_tick_ms += (int64_t)steps * (int64_t)CAVE_TICK_MS;
                if ((now_ms - cave_last_tick_ms) >= (int64_t)CAVE_TICK_MS * 3LL) {
                    cave_last_tick_ms = now_ms;
                }
            } else {
                cave_last_tick_ms = now_ms;
            }
        } else {
            cave_last_tick_ms = now_ms;
        }

        for (uint8_t s = 0U; s < steps && cave_anim_active; s++) {
            cave_tick_locked();
        }
        proc_render_active_locked();
        if (cave_anim_active && zmk_display_is_initialized()) {
            int64_t spent = k_uptime_get() - cave_last_tick_ms;
            int64_t delay = (int64_t)CAVE_TICK_MS - spent;
            if (delay < 5) {
                delay = 5;
            } else if (delay > (int64_t)CAVE_TICK_MS) {
                delay = (int64_t)CAVE_TICK_MS;
            }
            k_work_reschedule_for_queue(zmk_display_work_q(), &cave_tick_work, K_MSEC(delay));
        } else {
            cave_last_tick_ms = 0;
        }
    } else {
        cave_last_tick_ms = 0;
    }
    k_mutex_unlock(&proc_mutex);
}
#endif

/* ---------------------------------------------------------------------------
 * ZMK Event Listeners (Lightweight: update state structs & schedule redraw)
 * --------------------------------------------------------------------------- */
#ifdef SCREEN_ENABLE_SEISMOGRAPH
static int proc_keycode_listener(const zmk_event_t *eh) {
    const struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev == NULL || ev->usage_page != HID_USAGE_KEY) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (ev->keycode >= HID_USAGE_KEY_KEYBOARD_LEFTCONTROL &&
        ev->keycode <= HID_USAGE_KEY_KEYBOARD_RIGHT_GUI) {
        k_mutex_lock(&proc_mutex, K_FOREVER);
        if (ev->state) {
            if (held_mod_count < 8U) {
                held_mod_count++;
            }
        } else if (held_mod_count > 0U) {
            held_mod_count--;
        }
        k_mutex_unlock(&proc_mutex);
    }

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(procedural_keycode, proc_keycode_listener);
ZMK_SUBSCRIPTION(procedural_keycode, zmk_keycode_state_changed);
#endif /* SCREEN_ENABLE_SEISMOGRAPH */

static int proc_position_listener(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    int8_t idx36 = pos42_to_idx36(ev->position);
    if (idx36 < 0) {
        return ZMK_EV_EVENT_BUBBLE;
    }

#if defined(SCREEN_ENABLE_SEISMOGRAPH) || defined(SCREEN_ENABLE_ODOMETER_WPM)
    int64_t now_ms = k_uptime_get();
#endif
    bool need_redraw = false;

    k_mutex_lock(&proc_mutex, K_FOREVER);
    if (ev->state) {
        session_keys++;

#ifdef SCREEN_ENABLE_SEISMOGRAPH
        uint16_t delta_ms = 250U;
        if (last_key_ms > 0) {
            int64_t diff = now_ms - last_key_ms;
            if (diff < 0) {
                diff = 0;
            } else if (diff > 9999LL) {
                diff = 9999LL;
            }
            delta_ms = (uint16_t)diff;
        }
        last_key_ms = now_ms;
        seismo_on_key_locked(delta_ms, held_mod_count > 0U);
#endif
#ifdef SCREEN_ENABLE_ODOMETER_WPM
        odo_on_key_locked(now_ms);
#endif
#ifdef SCREEN_ENABLE_FALLING_SAND
        sand_drop_col_locked(idx36_to_col10[idx36]);
#endif
#ifdef SCREEN_ENABLE_HEATMAP_36
        if (heat_counts[idx36] < UINT16_MAX) {
            heat_counts[idx36]++;
        }
        if (heat_counts[idx36] > heat_max_count) {
            heat_max_count = heat_counts[idx36];
        }
        heat_down[idx36] = 1U;
#endif
#ifdef SCREEN_ENABLE_CAVE_FORMATIONS
        bool is_thumb = ((idx36 >= 15 && idx36 <= 17) || (idx36 >= 33 && idx36 <= 35));
        cave_on_key_locked(idx36_to_col7[idx36], is_thumb, idx36 >= 18);
        /* Skip duplicate full-screen redraw while cave_tick_work is already pending (~14 Hz) */
        if (active_mode == PROC_MODE_CAVE_FORMATIONS && cave_anim_active &&
            k_work_delayable_is_pending(&cave_tick_work)) {
            need_redraw = false;
        } else {
            need_redraw = (active_canvas != NULL && active_mode < PROC_MODE_COUNT);
        }
#else
        need_redraw = (active_canvas != NULL && active_mode < PROC_MODE_COUNT);
#endif
    } else {
#ifdef SCREEN_ENABLE_HEATMAP_36
        if (heat_down[idx36] != 0U) {
            heat_down[idx36] = 0U;
            need_redraw = (active_canvas != NULL && active_mode == PROC_MODE_HEATMAP_36);
        }
#endif
    }
    k_mutex_unlock(&proc_mutex);

    if (need_redraw && zmk_display_is_initialized()) {
        k_work_submit_to_queue(zmk_display_work_q(), &proc_redraw_work);
    }

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(procedural_position, proc_position_listener);
ZMK_SUBSCRIPTION(procedural_position, zmk_position_state_changed);

/* ---------------------------------------------------------------------------
 * Public lifecycle API (called from screen.c on display work queue)
 * --------------------------------------------------------------------------- */
static void sync_status_snapshot_locked(const struct status_state *state) {
    if (state == NULL) {
        return;
    }
    cached_layer = state->layer_index;
    cached_bt_idx = (state->active_profile_index >= 0 && state->active_profile_index < 5)
                        ? (uint8_t)state->active_profile_index
                        : 0U;
    cached_bt_conn = state->active_profile_connected;
    cached_bat_l = state->battery;
    cached_bat_r = state->battery_p;
    cached_chg_l = state->charging;
}

void procedural_enter(lv_obj_t *canvas, enum procedural_mode_id mode,
                      const struct status_state *state, bool dark_mode, bool paused) {
    k_mutex_lock(&proc_mutex, K_FOREVER);
    active_canvas = canvas;
    active_mode = mode;
    proc_dark_mode = dark_mode;
    proc_paused = paused;
    last_theme_tap_ms = 0;
    last_theme_tap_mode = PROC_MODE_COUNT;
    sync_status_snapshot_locked(state);
    proc_render_active_locked();
    proc_sync_timers_locked();
    k_mutex_unlock(&proc_mutex);
}

void procedural_leave(void) {
    k_mutex_lock(&proc_mutex, K_FOREVER);
    active_canvas = NULL;
    active_mode = PROC_MODE_COUNT;
    last_theme_tap_ms = 0;
    last_theme_tap_mode = PROC_MODE_COUNT;
    proc_cancel_all_timers();
    k_mutex_unlock(&proc_mutex);
}

enum procedural_theme_result procedural_handle_toggle_theme(bool dark_mode) {
    enum procedural_theme_result res = PROC_THEME_REPURPOSED;
    int64_t now_ms = k_uptime_get();

    k_mutex_lock(&proc_mutex, K_FOREVER);
    if (active_canvas != NULL && active_mode < PROC_MODE_COUNT) {
#ifdef SCREEN_ENABLE_FALLING_SAND
        if (active_mode == PROC_MODE_FALLING_SAND) {
            /* Repurpose &toggle_theme as wind-gust clear; do not invert theme. */
            sand_trigger_wind_locked();
            proc_render_active_locked();
            proc_sync_timers_locked();
            res = PROC_THEME_REPURPOSED;
        } else
#endif
        {
            bool is_double_tap =
                (last_theme_tap_ms > 0 && last_theme_tap_mode == active_mode &&
                 (now_ms - last_theme_tap_ms) <= DOUBLE_TAP_RESET_MS);
            proc_dark_mode = dark_mode;

#ifdef SCREEN_ENABLE_ODOMETER_WPM
            if (is_double_tap && active_mode == PROC_MODE_ODOMETER_WPM) {
                odo_reset_session_locked();
                last_theme_tap_ms = 0;
                last_theme_tap_mode = PROC_MODE_COUNT;
                proc_render_active_locked();
                proc_sync_timers_locked();
                res = PROC_THEME_RESET;
            } else
#endif
#ifdef SCREEN_ENABLE_HEATMAP_36
            if (is_double_tap && active_mode == PROC_MODE_HEATMAP_36) {
                heat_reset_session_locked();
                last_theme_tap_ms = 0;
                last_theme_tap_mode = PROC_MODE_COUNT;
                proc_render_active_locked();
                res = PROC_THEME_RESET;
            } else
#endif
#ifdef SCREEN_ENABLE_CAVE_FORMATIONS
            if (is_double_tap && active_mode == PROC_MODE_CAVE_FORMATIONS) {
                cave_reset_all_locked(true, false);
                last_theme_tap_ms = 0;
                last_theme_tap_mode = PROC_MODE_COUNT;
                proc_render_active_locked();
                proc_sync_timers_locked();
                res = PROC_THEME_RESET;
            } else
#endif
            {
                ARG_UNUSED(is_double_tap);
                last_theme_tap_ms = now_ms;
                last_theme_tap_mode = active_mode;
                proc_render_active_locked();
                res = PROC_THEME_TOGGLED;
            }
        }
    }
    k_mutex_unlock(&proc_mutex);
    return res;
}

void procedural_set_paused(bool paused) {
    k_mutex_lock(&proc_mutex, K_FOREVER);
    proc_paused = paused;
    if (active_canvas != NULL && active_mode < PROC_MODE_COUNT) {
        proc_sync_timers_locked();
        proc_render_active_locked();
    }
    k_mutex_unlock(&proc_mutex);
}

void procedural_on_layer_changed(const struct status_state *state) {
    k_mutex_lock(&proc_mutex, K_FOREVER);
    uint8_t prev_layer = cached_layer;
    sync_status_snapshot_locked(state);
#ifdef SCREEN_ENABLE_SEISMOGRAPH
    if (cached_layer != prev_layer) {
        seismo_layer_tick[SEISMO_W - 1U] = 1U;
        seismo_idle_ticks = 0U;
        seismo_active = true;
    }
#else
    ARG_UNUSED(prev_layer);
#endif
    if (active_canvas != NULL && active_mode < PROC_MODE_COUNT) {
        proc_render_active_locked();
        proc_sync_timers_locked();
    }
    k_mutex_unlock(&proc_mutex);
}

void procedural_on_status_changed(const struct status_state *state) {
    k_mutex_lock(&proc_mutex, K_FOREVER);
    sync_status_snapshot_locked(state);
    if (active_canvas != NULL && active_mode < PROC_MODE_COUNT) {
        proc_render_active_locked();
    }
    k_mutex_unlock(&proc_mutex);
}

#endif /* SCREEN_HAS_PROCEDURAL */
