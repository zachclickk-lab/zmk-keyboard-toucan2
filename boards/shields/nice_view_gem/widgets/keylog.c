/*
 * Shared 512-event keystroke ring buffer and dense upward-wrapping keylog wall
 * renderer for Toucan 2's 144x168 Sharp MIP central display (LVGL v8).
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <dt-bindings/zmk/hid_usage.h>
#include <dt-bindings/zmk/hid_usage_pages.h>
#include <dt-bindings/zmk/modifiers.h>
#include <zmk/display.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/hid.h>
#include <zmk/keys.h>

#include "../assets/keylog_fonts.h"
#include "keylog.h"
#ifdef SCREEN_ENABLE_DANCING_BABY
#include "../assets/dancing_baby_frames.h"
#endif
#ifdef SCREEN_HAS_SHARED_CANVAS
#include "keylog_canvas.h"
#endif
#ifdef SCREEN_HAS_PROCEDURAL
#include "procedural.h"
#endif
#include "util.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#ifdef SCREEN_HAS_KEYLOG_WIDGET

#define KEYLOG_TOAST_MS 1000U

#ifdef SCREEN_HAS_KEYLOG

#define KEYLOG_RING_CAPACITY 512U
#define KEYLOG_DELTA_MAX_MS  9999U
#define MOD_MASK_SHIFT       (MOD_LSFT | MOD_RSFT)

#ifdef SCREEN_HAS_KEYLOG_LABEL
#define KEYLOG_MAX_CELLS     (24U * 21U) /* 504 cells (6x8 mode) */
#define KEYLOG_WALL_BUF_SIZE 1600U       /* UTF-8 worst-case + newlines + NUL */
#define KEYLOG_CURSOR_BUF_SZ 16U
#endif

#ifdef SCREEN_ENABLE_DANCING_BABY
#define BABY_MIN_FRAME_INTERVAL_MS 140U /* ~7 FPS cap to prevent Sharp MIP SPI bus saturation */
#endif
#ifdef SCREEN_ENABLE_BRAWL
#define BRAWL_IDLE_TIMEOUT_MS 400U /* One-shot return-to-idle delay after typing pauses */
#endif

struct keylog_style_spec {
    const lv_font_t *font;
    const char *toast_text;
    uint8_t cols;
    uint8_t rows;
    uint8_t char_w;
    uint8_t line_pitch;
    uint8_t line_space;
    uint8_t grid_x;
    uint8_t grid_y;
    bool bordered;
    bool symbolic;
    bool is_canvas;
};

#ifdef SCREEN_HAS_KEYLOG_LABEL
#define KEYLOG_LABEL_SPEC_6X8(_toast)                                                              \
    {                                                                                              \
        .font = &keylog_font_6x8,                                                                  \
        .toast_text = (_toast),                                                                    \
        .cols = 24,                                                                                \
        .rows = 21,                                                                                \
        .char_w = 6,                                                                               \
        .line_pitch = 8,                                                                           \
        .line_space = 0,                                                                           \
        .grid_x = 0,                                                                               \
        .grid_y = 0,                                                                               \
        .bordered = false,                                                                         \
        .symbolic = false,                                                                         \
    }

#define KEYLOG_LABEL_SPEC_8X8(_toast)                                                              \
    {                                                                                              \
        .font = &lv_font_unscii_8,                                                                 \
        .toast_text = (_toast),                                                                    \
        .cols = 18,                                                                                \
        .rows = 18,                                                                                \
        .char_w = 8,                                                                               \
        /* lv_font_unscii_8.line_height is 9 (8px glyph + 1px vertical spacing): 18*9=162px */     \
        .line_pitch = 9,                                                                           \
        .line_space = 0,                                                                           \
        .grid_x = 0,                                                                               \
        .grid_y = 3,                                                                               \
        .bordered = false,                                                                         \
        .symbolic = false,                                                                         \
    }

#define KEYLOG_LABEL_SPEC_6X8_SYM(_toast)                                                          \
    {                                                                                              \
        .font = &keylog_font_6x8,                                                                  \
        .toast_text = (_toast),                                                                    \
        .cols = 23,                                                                                \
        .rows = 20,                                                                                \
        .char_w = 6,                                                                               \
        .line_pitch = 8,                                                                           \
        .line_space = 0,                                                                           \
        /* 23*6=138px inside 142px content area (2px inset), 20*8=160px inside 166px (3px inset) */\
        .grid_x = 2,                                                                               \
        .grid_y = 3,                                                                               \
        .bordered = true,                                                                          \
        .symbolic = true,                                                                          \
    }

#define KEYLOG_LABEL_SPEC_6X12_SYM(_toast)                                                         \
    {                                                                                              \
        .font = &keylog_font_6x12,                                                                 \
        .toast_text = (_toast),                                                                    \
        .cols = 23,                                                                                \
        .rows = 13,                                                                                \
        .char_w = 6,                                                                               \
        .line_pitch = 12,                                                                          \
        .line_space = 0,                                                                           \
        /* 23*6=138px inside 142px content area (2px inset), 13*12=156px inside 166px (5px inset) */\
        .grid_x = 2,                                                                               \
        .grid_y = 5,                                                                               \
        .bordered = true,                                                                          \
        .symbolic = true,                                                                          \
    }
#endif /* SCREEN_HAS_KEYLOG_LABEL */

#ifdef SCREEN_HAS_KEYLOG_CANVAS
#define KEYLOG_CANVAS_SPEC(_toast)                                                                 \
    {                                                                                              \
        .toast_text = (_toast),                                                                    \
        .is_canvas = true,                                                                         \
    }
#endif /* SCREEN_HAS_KEYLOG_CANVAS */

static const struct keylog_style_spec style_specs[KEYLOG_STYLE_COUNT] = {
    SCREEN_KEYLOG_STYLE_SPECS_TABLE
};

/* Shared static keystroke history ring buffer (512 events). */
K_MUTEX_DEFINE(keylog_mutex);
static struct keylog_event ring_buf[KEYLOG_RING_CAPACITY];
static uint16_t ring_head = 0;  /* Next write index */
static uint16_t ring_count = 0; /* Valid entries [0..KEYLOG_RING_CAPACITY] */
static int64_t last_event_uptime_ms = 0;
static bool has_last_event_uptime = false;
static keylog_notify_cb_t notify_cb = NULL;

/* Tracks standalone non-shift modifier tap vs hold-chord so chords don't spam CTL/ALT/GUI. */
static uint32_t pending_mod_kc = 0;

#ifdef SCREEN_HAS_KEYLOG_LABEL
/* Static LVGL label buffers (zero heap allocation on keypress redraws). */
static uint16_t cell_cp[KEYLOG_MAX_CELLS];
static char wall_text_buf[KEYLOG_WALL_BUF_SIZE];
static char cursor_text_buf[KEYLOG_CURSOR_BUF_SZ];
#endif

#ifdef SCREEN_ENABLE_BRAWL
/* Single one-shot idle reset timer for BRAWL profile (zero polling timers while idle). */
static struct keylog_widget *active_brawl_widget = NULL;
static atomic_t brawl_last_keydown_ms = ATOMIC_INIT(0);

static void brawl_idle_work_cb(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(brawl_idle_work, brawl_idle_work_cb);
#endif

#if defined(SCREEN_ENABLE_BRAWL) || defined(SCREEN_ENABLE_DANCING_BABY)
static void trigger_keylog_notify(void) {
    k_mutex_lock(&keylog_mutex, K_FOREVER);
    keylog_notify_cb_t cb = notify_cb;
    k_mutex_unlock(&keylog_mutex);
    if (cb != NULL) {
        cb();
    }
}
#endif

static void ring_push(uint8_t kind, char ch) {
    int64_t now_ms = k_uptime_get();

    k_mutex_lock(&keylog_mutex, K_FOREVER);

    uint16_t delta_ms = 0;
    if (has_last_event_uptime) {
        int64_t diff = now_ms - last_event_uptime_ms;
        if (diff < 0) {
            diff = 0;
        } else if (diff > (int64_t)KEYLOG_DELTA_MAX_MS) {
            diff = (int64_t)KEYLOG_DELTA_MAX_MS;
        }
        delta_ms = (uint16_t)diff;
    }
    last_event_uptime_ms = now_ms;
    has_last_event_uptime = true;

#ifdef SCREEN_ENABLE_RECEIPT
    /* For Typewriter Tape + Strikethrough: Backspace strikes the most recent unstruck char. */
    if (kind == KEYLOG_TOK_BSPC && ring_count > 0U) {
        uint16_t remaining = ring_count;
        uint16_t idx = ring_head;
        while (remaining > 0U) {
            idx = (uint16_t)((idx + KEYLOG_RING_CAPACITY - 1U) % KEYLOG_RING_CAPACITY);
            remaining--;
            if (ring_buf[idx].kind == KEYLOG_TOK_CHAR && !ring_buf[idx].struck) {
                ring_buf[idx].struck = true;
                break;
            }
        }
    }
#endif

    ring_buf[ring_head].kind = kind;
    ring_buf[ring_head].ch = ch;
    ring_buf[ring_head].delta_ms = delta_ms;
    ring_buf[ring_head].struck = false;
    ring_head = (uint16_t)((ring_head + 1U) % KEYLOG_RING_CAPACITY);
    if (ring_count < KEYLOG_RING_CAPACITY) {
        ring_count++;
    }
    keylog_notify_cb_t cb = notify_cb;
    k_mutex_unlock(&keylog_mutex);

    if (cb != NULL) {
        cb();
    }
}

void keylog_history_clear(void) {
    k_mutex_lock(&keylog_mutex, K_FOREVER);
    memset(ring_buf, 0, sizeof(ring_buf));
    ring_head = 0;
    ring_count = 0;
    last_event_uptime_ms = 0;
    has_last_event_uptime = false;
    k_mutex_unlock(&keylog_mutex);
    pending_mod_kc = 0;
}

void keylog_set_notify_cb(keylog_notify_cb_t cb) {
    k_mutex_lock(&keylog_mutex, K_FOREVER);
    notify_cb = cb;
    k_mutex_unlock(&keylog_mutex);
}

void keylog_ring_lock(void) {
    k_mutex_lock(&keylog_mutex, K_FOREVER);
}

void keylog_ring_unlock(void) {
    k_mutex_unlock(&keylog_mutex);
}

uint16_t keylog_ring_count_locked(void) {
    return ring_count;
}

const struct keylog_event *keylog_ring_get_oldest_locked(uint16_t idx) {
    uint16_t oldest = (uint16_t)((ring_head + KEYLOG_RING_CAPACITY - ring_count) %
                                 KEYLOG_RING_CAPACITY);
    uint16_t pos = (uint16_t)((oldest + idx) % KEYLOG_RING_CAPACITY);
    return &ring_buf[pos];
}

const struct keylog_event *keylog_ring_get_newest_locked(uint16_t rev_idx) {
    uint16_t pos = (uint16_t)((ring_head + KEYLOG_RING_CAPACITY - 1U - rev_idx) %
                              KEYLOG_RING_CAPACITY);
    return &ring_buf[pos];
}

static bool hid_to_event(uint32_t kc, bool shifted, struct keylog_event *out) {
    if (kc >= HID_USAGE_KEY_KEYBOARD_A && kc <= HID_USAGE_KEY_KEYBOARD_Z) {
        out->kind = KEYLOG_TOK_CHAR;
        out->ch = (char)((shifted ? 'A' : 'a') + (kc - HID_USAGE_KEY_KEYBOARD_A));
        return true;
    }

    if (kc >= HID_USAGE_KEY_KEYBOARD_1_AND_EXCLAMATION &&
        kc <= HID_USAGE_KEY_KEYBOARD_0_AND_RIGHT_PARENTHESIS) {
        static const char unshifted_nums[10] = "1234567890";
        static const char shifted_nums[10] = "!@#$%^&*()";
        uint32_t idx = kc - HID_USAGE_KEY_KEYBOARD_1_AND_EXCLAMATION;
        out->kind = KEYLOG_TOK_CHAR;
        out->ch = shifted ? shifted_nums[idx] : unshifted_nums[idx];
        return true;
    }

    if (kc >= HID_USAGE_KEY_KEYPAD_1_AND_END && kc <= HID_USAGE_KEY_KEYPAD_0_AND_INSERT) {
        static const char kp_nums[10] = "1234567890";
        out->kind = KEYLOG_TOK_CHAR;
        out->ch = kp_nums[kc - HID_USAGE_KEY_KEYPAD_1_AND_END];
        return true;
    }

    out->kind = KEYLOG_TOK_CHAR;
    switch (kc) {
    case HID_USAGE_KEY_KEYBOARD_MINUS_AND_UNDERSCORE:
        out->ch = shifted ? '_' : '-';
        return true;
    case HID_USAGE_KEY_KEYBOARD_EQUAL_AND_PLUS:
        out->ch = shifted ? '+' : '=';
        return true;
    case HID_USAGE_KEY_KEYBOARD_LEFT_BRACKET_AND_LEFT_BRACE:
        out->ch = shifted ? '{' : '[';
        return true;
    case HID_USAGE_KEY_KEYBOARD_RIGHT_BRACKET_AND_RIGHT_BRACE:
        out->ch = shifted ? '}' : ']';
        return true;
    case HID_USAGE_KEY_KEYBOARD_BACKSLASH_AND_PIPE:
    case HID_USAGE_KEY_KEYBOARD_NON_US_HASH_AND_TILDE:
        out->ch = shifted ? '|' : '\\';
        return true;
    case HID_USAGE_KEY_KEYBOARD_SEMICOLON_AND_COLON:
        out->ch = shifted ? ':' : ';';
        return true;
    case HID_USAGE_KEY_KEYBOARD_APOSTROPHE_AND_QUOTE:
        out->ch = shifted ? '"' : '\'';
        return true;
    case HID_USAGE_KEY_KEYBOARD_GRAVE_ACCENT_AND_TILDE:
        out->ch = shifted ? '~' : '`';
        return true;
    case HID_USAGE_KEY_KEYBOARD_COMMA_AND_LESS_THAN:
        out->ch = shifted ? '<' : ',';
        return true;
    case HID_USAGE_KEY_KEYBOARD_PERIOD_AND_GREATER_THAN:
        out->ch = shifted ? '>' : '.';
        return true;
    case HID_USAGE_KEY_KEYBOARD_SLASH_AND_QUESTION_MARK:
        out->ch = shifted ? '?' : '/';
        return true;
    case HID_USAGE_KEY_KEYPAD_SLASH:
        out->ch = '/';
        return true;
    case HID_USAGE_KEY_KEYPAD_ASTERISK:
        out->ch = '*';
        return true;
    case HID_USAGE_KEY_KEYPAD_MINUS:
        out->ch = '-';
        return true;
    case HID_USAGE_KEY_KEYPAD_PLUS:
        out->ch = '+';
        return true;
    case HID_USAGE_KEY_KEYPAD_PERIOD_AND_DELETE:
        out->ch = '.';
        return true;
    case HID_USAGE_KEY_KEYBOARD_SPACEBAR:
        out->kind = KEYLOG_TOK_SPACE;
        out->ch = ' ';
        return true;
    case HID_USAGE_KEY_KEYBOARD_RETURN_ENTER:
    case HID_USAGE_KEY_KEYPAD_ENTER:
        out->kind = KEYLOG_TOK_ENTER;
        out->ch = '\n';
        return true;
    case HID_USAGE_KEY_KEYBOARD_DELETE_BACKSPACE:
        out->kind = KEYLOG_TOK_BSPC;
        out->ch = 0;
        return true;
    case HID_USAGE_KEY_KEYBOARD_TAB:
        out->kind = KEYLOG_TOK_TAB;
        out->ch = 0;
        return true;
    case HID_USAGE_KEY_KEYBOARD_ESCAPE:
        out->kind = KEYLOG_TOK_ESC;
        out->ch = 0;
        return true;
    case HID_USAGE_KEY_KEYBOARD_DELETE_FORWARD:
        out->kind = KEYLOG_TOK_DEL;
        out->ch = 0;
        return true;
    case HID_USAGE_KEY_KEYBOARD_UPARROW:
        out->kind = KEYLOG_TOK_UP;
        out->ch = 0;
        return true;
    case HID_USAGE_KEY_KEYBOARD_DOWNARROW:
        out->kind = KEYLOG_TOK_DOWN;
        out->ch = 0;
        return true;
    case HID_USAGE_KEY_KEYBOARD_LEFTARROW:
        out->kind = KEYLOG_TOK_LEFT;
        out->ch = 0;
        return true;
    case HID_USAGE_KEY_KEYBOARD_RIGHTARROW:
        out->kind = KEYLOG_TOK_RIGHT;
        out->ch = 0;
        return true;
    default:
        return false;
    }
}

static bool mod_kc_to_token(uint32_t kc, uint8_t *kind_out) {
    switch (kc) {
    case HID_USAGE_KEY_KEYBOARD_LEFTCONTROL:
    case HID_USAGE_KEY_KEYBOARD_RIGHTCONTROL:
        *kind_out = KEYLOG_TOK_CTRL;
        return true;
    case HID_USAGE_KEY_KEYBOARD_LEFTALT:
    case HID_USAGE_KEY_KEYBOARD_RIGHTALT:
        *kind_out = KEYLOG_TOK_ALT;
        return true;
    case HID_USAGE_KEY_KEYBOARD_LEFT_GUI:
    case HID_USAGE_KEY_KEYBOARD_RIGHT_GUI:
        *kind_out = KEYLOG_TOK_GUI;
        return true;
    default:
        return false;
    }
}

static int keylog_keycode_listener(const zmk_event_t *eh) {
    const struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

#ifdef SCREEN_ENABLE_BRAWL
    /* Actuate BRAWL fight punch on every key-down while BRAWL is active. */
    bool brawl_advanced = false;
    if (ev->state && keylog_canvas_brawl_on_keypress()) {
        brawl_advanced = true;
        atomic_set(&brawl_last_keydown_ms, (atomic_val_t)(uint32_t)k_uptime_get());
        if (zmk_display_is_initialized()) {
            k_work_reschedule_for_queue(zmk_display_work_q(), &brawl_idle_work,
                                        K_MSEC(BRAWL_IDLE_TIMEOUT_MS));
        }
    }
#endif

    if (ev->usage_page != HID_USAGE_KEY) {
#ifdef SCREEN_ENABLE_BRAWL
        if (brawl_advanced) {
            trigger_keylog_notify();
        }
#endif
        return ZMK_EV_EVENT_BUBBLE;
    }

    /* Omit standalone Shift presses completely so Shift never spams SHF. */
    if (ev->keycode == HID_USAGE_KEY_KEYBOARD_LEFTSHIFT ||
        ev->keycode == HID_USAGE_KEY_KEYBOARD_RIGHTSHIFT) {
#ifdef SCREEN_ENABLE_BRAWL
        if (brawl_advanced) {
            trigger_keylog_notify();
        }
#endif
        return ZMK_EV_EVENT_BUBBLE;
    }

    /* Log CTL/ALT/GUI only if tapped standalone (not held for a shortcut chord). */
    uint8_t mod_kind = 0;
    if (mod_kc_to_token(ev->keycode, &mod_kind)) {
        if (ev->state) {
            pending_mod_kc = ev->keycode;
#ifdef SCREEN_ENABLE_BRAWL
            if (brawl_advanced) {
                trigger_keylog_notify();
            }
#endif
        } else if (pending_mod_kc == ev->keycode) {
            pending_mod_kc = 0;
            ring_push(mod_kind, 0);
        }
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (!ev->state) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    /* A real key was pressed while any modifier was down -> cancel standalone mod tap. */
    pending_mod_kc = 0;

#ifdef SCREEN_ENABLE_DANCING_BABY
    /* Advance Dancing Baby Hacker-Typer lyric cursor on every non-modifier key-down. */
    bool baby_advanced = keylog_canvas_baby_on_keypress();
#endif

    zmk_mod_flags_t mods =
        ev->implicit_modifiers | ev->explicit_modifiers | zmk_hid_get_explicit_mods();
    bool shifted = (mods & MOD_MASK_SHIFT) != 0;

    struct keylog_event resolved;
    if (hid_to_event(ev->keycode, shifted, &resolved)) {
        ring_push(resolved.kind, resolved.ch);
#if defined(SCREEN_ENABLE_BRAWL) && defined(SCREEN_ENABLE_DANCING_BABY)
    } else if (baby_advanced || brawl_advanced) {
        trigger_keylog_notify();
#elif defined(SCREEN_ENABLE_DANCING_BABY)
    } else if (baby_advanced) {
        trigger_keylog_notify();
#elif defined(SCREEN_ENABLE_BRAWL)
    } else if (brawl_advanced) {
        trigger_keylog_notify();
#endif
    }

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(nice_view_gem_keylog, keylog_keycode_listener);
ZMK_SUBSCRIPTION(nice_view_gem_keylog, zmk_keycode_state_changed);

#ifdef SCREEN_HAS_KEYLOG_LABEL
/* Format a keylog_event into 1..3 Unicode codepoints (max 3). */
static uint8_t format_event_codepoints(const struct keylog_event *ev, bool symbolic,
                                       uint16_t out[3]) {
    if (ev->kind == KEYLOG_TOK_CHAR) {
        out[0] = (uint8_t)ev->ch;
        return 1;
    }

    if (symbolic) {
        switch (ev->kind) {
        case KEYLOG_TOK_SPACE:
            out[0] = 0x00B7U; /* '·' */
            return 1;
        case KEYLOG_TOK_ENTER:
            out[0] = 0x21B5U; /* '↵' */
            return 1;
        case KEYLOG_TOK_BSPC:
            out[0] = 0x00ABU; /* '«' */
            return 1;
        case KEYLOG_TOK_TAB:
            out[0] = 0x21E5U; /* '⇥' */
            return 1;
        case KEYLOG_TOK_DEL:
            out[0] = 'x';
            return 1;
        case KEYLOG_TOK_ESC:
            out[0] = '^';
            return 1;
        case KEYLOG_TOK_UP:
            out[0] = '^';
            return 1;
        case KEYLOG_TOK_DOWN:
            out[0] = 'v';
            return 1;
        case KEYLOG_TOK_LEFT:
            out[0] = '<';
            return 1;
        case KEYLOG_TOK_RIGHT:
            out[0] = '>';
            return 1;
        case KEYLOG_TOK_CTRL:
            out[0] = 'C';
            return 1;
        case KEYLOG_TOK_ALT:
            out[0] = 'A';
            return 1;
        case KEYLOG_TOK_GUI:
            out[0] = 'G';
            return 1;
        default:
            out[0] = '?';
            return 1;
        }
    }

    const char *tok = "?";
    switch (ev->kind) {
    case KEYLOG_TOK_SPACE:
        tok = "SPC";
        break;
    case KEYLOG_TOK_ENTER:
        tok = "ENT";
        break;
    case KEYLOG_TOK_BSPC:
        tok = "BSP";
        break;
    case KEYLOG_TOK_TAB:
        tok = "TAB";
        break;
    case KEYLOG_TOK_ESC:
        tok = "ESC";
        break;
    case KEYLOG_TOK_DEL:
        tok = "DEL";
        break;
    case KEYLOG_TOK_CTRL:
        tok = "CTL";
        break;
    case KEYLOG_TOK_ALT:
        tok = "ALT";
        break;
    case KEYLOG_TOK_GUI:
        tok = "GUI";
        break;
    case KEYLOG_TOK_UP:
        tok = "UP";
        break;
    case KEYLOG_TOK_DOWN:
        tok = "DN";
        break;
    case KEYLOG_TOK_LEFT:
        tok = "LT";
        break;
    case KEYLOG_TOK_RIGHT:
        tok = "RT";
        break;
    default:
        tok = "?";
        break;
    }

    uint8_t n = 0;
    while (tok[n] != '\0' && n < 3U) {
        out[n] = (uint8_t)tok[n];
        n++;
    }
    return n;
}

static size_t append_utf8(char *dst, size_t pos, size_t cap, uint16_t cp) {
    if (cp < 0x80U) {
        if (pos + 1U < cap) {
            dst[pos++] = (char)cp;
        }
    } else if (cp < 0x800U) {
        if (pos + 2U < cap) {
            dst[pos++] = (char)(0xC0U | (cp >> 6));
            dst[pos++] = (char)(0x80U | (cp & 0x3FU));
        }
    } else {
        if (pos + 3U < cap) {
            dst[pos++] = (char)(0xE0U | (cp >> 12));
            dst[pos++] = (char)(0x80U | ((cp >> 6) & 0x3FU));
            dst[pos++] = (char)(0x80U | (cp & 0x3FU));
        }
    }
    return pos;
}
#endif /* SCREEN_HAS_KEYLOG_LABEL */

#endif /* SCREEN_HAS_KEYLOG */

static void cancel_toast_timer(struct keylog_widget *kw) {
    if (kw->toast_timer != NULL) {
        lv_timer_del(kw->toast_timer);
        kw->toast_timer = NULL;
    }
}

#ifdef SCREEN_ENABLE_DANCING_BABY
static void stop_baby_timer(struct keylog_widget *kw) {
    if (kw->baby_timer != NULL) {
        lv_timer_del(kw->baby_timer);
        kw->baby_timer = NULL;
    }
}

static void baby_timer_cb(lv_timer_t *timer) {
    struct keylog_widget *kw = (struct keylog_widget *)timer->user_data;
    if (kw == NULL || !kw->visible || kw->anim_paused ||
        kw->style != KEYLOG_STYLE_DANCING_BABY) {
        return;
    }
    keylog_canvas_baby_advance_frame();
    keylog_canvas_render(kw->canvas, kw->style, kw->dark_mode);
}

static void sync_baby_timer(struct keylog_widget *kw) {
    bool should_run =
        (kw != NULL && kw->visible && !kw->anim_paused &&
         kw->style == KEYLOG_STYLE_DANCING_BABY);

    if (should_run) {
        if (kw->baby_timer == NULL) {
            uint32_t period_ms = (DANCING_BABY_FRAME_MS < BABY_MIN_FRAME_INTERVAL_MS)
                                     ? BABY_MIN_FRAME_INTERVAL_MS
                                     : DANCING_BABY_FRAME_MS;
            kw->baby_timer = lv_timer_create(baby_timer_cb, period_ms, kw);
        }
    } else if (kw != NULL) {
        stop_baby_timer(kw);
    }
}
#endif /* SCREEN_ENABLE_DANCING_BABY */

static void toast_timer_cb(lv_timer_t *timer) {
    struct keylog_widget *kw = (struct keylog_widget *)timer->user_data;
    if (kw != NULL) {
        if (kw->toast_lbl != NULL) {
            lv_obj_add_flag(kw->toast_lbl, LV_OBJ_FLAG_HIDDEN);
        }
        /* Timer has repeat_count == 1, so LVGL deletes it automatically right after this cb. */
        kw->toast_timer = NULL;
    }
}

static void show_toast(struct keylog_widget *kw, const char *text) {
    if (kw == NULL || kw->toast_lbl == NULL || text == NULL) {
        return;
    }
    cancel_toast_timer(kw);
    lv_label_set_text_static(kw->toast_lbl, text);
    lv_obj_clear_flag(kw->toast_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(kw->toast_lbl);
    kw->toast_timer = lv_timer_create(toast_timer_cb, KEYLOG_TOAST_MS, kw);
    if (kw->toast_timer != NULL) {
        lv_timer_set_repeat_count(kw->toast_timer, 1);
    }
}

#ifdef SCREEN_HAS_KEYLOG
static void apply_style_visuals(struct keylog_widget *kw, const struct keylog_style_spec *spec) {
#if !defined(SCREEN_HAS_KEYLOG_LABEL) || !defined(SCREEN_HAS_KEYLOG_CANVAS)
    ARG_UNUSED(spec);
#endif
#ifdef SCREEN_ENABLE_DANCING_BABY
    /* Lock Dancing Baby to physical Dark Mode on Sharp MIP (see keylog_canvas_render). */
    bool effective_dark =
        (kw->style == KEYLOG_STYLE_DANCING_BABY) ? false : kw->dark_mode;
#else
    bool effective_dark = kw->dark_mode;
#endif
    lv_color_t bg = effective_dark ? lv_color_black() : lv_color_white();
    lv_color_t fg = effective_dark ? lv_color_white() : lv_color_black();

    lv_obj_set_style_bg_color(kw->container, bg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(kw->container, LV_OPA_COVER, LV_PART_MAIN);

    if (spec->is_canvas) {
        lv_obj_set_style_border_width(kw->container, 0, LV_PART_MAIN);
#ifdef SCREEN_HAS_KEYLOG_LABEL
        lv_obj_add_flag(kw->wall_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(kw->cursor_lbl, LV_OBJ_FLAG_HIDDEN);
#endif
#ifdef SCREEN_HAS_SHARED_CANVAS
        if (kw->canvas != NULL) {
            lv_obj_clear_flag(kw->canvas, LV_OBJ_FLAG_HIDDEN);
        }
#endif
    } else {
#ifdef SCREEN_HAS_SHARED_CANVAS
        if (kw->canvas != NULL) {
            lv_obj_add_flag(kw->canvas, LV_OBJ_FLAG_HIDDEN);
        }
#endif
#ifdef SCREEN_HAS_KEYLOG_LABEL
        lv_obj_clear_flag(kw->wall_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(kw->cursor_lbl, LV_OBJ_FLAG_HIDDEN);

        if (spec->bordered) {
            lv_obj_set_style_border_color(kw->container, fg, LV_PART_MAIN);
            lv_obj_set_style_border_width(kw->container, 1, LV_PART_MAIN);
            lv_obj_set_style_border_opa(kw->container, LV_OPA_COVER, LV_PART_MAIN);
        } else {
            lv_obj_set_style_border_width(kw->container, 0, LV_PART_MAIN);
        }

        lv_coord_t grid_w = (lv_coord_t)spec->cols * spec->char_w;
        lv_coord_t grid_h = (lv_coord_t)spec->rows * spec->line_pitch;

        lv_obj_set_pos(kw->wall_lbl, spec->grid_x, spec->grid_y);
        lv_obj_set_size(kw->wall_lbl, grid_w, grid_h);
        lv_obj_set_style_text_font(kw->wall_lbl, spec->font, LV_PART_MAIN);
        lv_obj_set_style_text_color(kw->wall_lbl, fg, LV_PART_MAIN);
        lv_obj_set_style_text_line_space(kw->wall_lbl, spec->line_space, LV_PART_MAIN);
        lv_obj_set_style_text_letter_space(kw->wall_lbl, 0, LV_PART_MAIN);

        /* Inverted bottom-right cursor overlay (swapped fg/bg, solid opaque). */
        lv_obj_set_style_text_font(kw->cursor_lbl, spec->font, LV_PART_MAIN);
        lv_obj_set_style_bg_color(kw->cursor_lbl, fg, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(kw->cursor_lbl, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_text_color(kw->cursor_lbl, bg, LV_PART_MAIN);
        lv_obj_set_style_text_line_space(kw->cursor_lbl, spec->line_space, LV_PART_MAIN);
        lv_obj_set_style_text_letter_space(kw->cursor_lbl, 0, LV_PART_MAIN);
#endif
    }

    /* High-contrast 1-second profile toast pill. */
    lv_obj_set_style_bg_color(kw->toast_lbl, fg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(kw->toast_lbl, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_text_color(kw->toast_lbl, bg, LV_PART_MAIN);
    lv_obj_set_style_border_color(kw->toast_lbl, bg, LV_PART_MAIN);
    lv_obj_set_style_border_width(kw->toast_lbl, 1, LV_PART_MAIN);
    lv_obj_set_style_border_opa(kw->toast_lbl, LV_OPA_COVER, LV_PART_MAIN);
}
#endif /* SCREEN_HAS_KEYLOG */

void keylog_widget_init(struct keylog_widget *kw, lv_obj_t *parent) {
    memset(kw, 0, sizeof(*kw));

    kw->container = lv_obj_create(parent);
    lv_obj_set_size(kw->container, SCREEN_WIDTH, SCREEN_HEIGHT);
    lv_obj_align(kw->container, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_pad_all(kw->container, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(kw->container, 0, LV_PART_MAIN);
    lv_obj_clear_flag(kw->container, LV_OBJ_FLAG_SCROLLABLE);

#ifdef SCREEN_HAS_KEYLOG_LABEL
    kw->wall_lbl = lv_label_create(kw->container);
    lv_label_set_long_mode(kw->wall_lbl, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_pad_all(kw->wall_lbl, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(kw->wall_lbl, LV_OPA_TRANSP, LV_PART_MAIN);

    kw->cursor_lbl = lv_label_create(kw->container);
    lv_label_set_long_mode(kw->cursor_lbl, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_pad_all(kw->cursor_lbl, 0, LV_PART_MAIN);
#endif

#ifdef SCREEN_HAS_SHARED_CANVAS
    kw->canvas = keylog_canvas_create(kw->container);
#endif

    kw->toast_lbl = lv_label_create(kw->container);
    lv_obj_set_style_text_font(kw->toast_lbl, &keylog_font_6x8, LV_PART_MAIN);
    lv_obj_set_style_pad_left(kw->toast_lbl, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_right(kw->toast_lbl, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_top(kw->toast_lbl, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(kw->toast_lbl, 2, LV_PART_MAIN);
    lv_obj_set_pos(kw->toast_lbl, 4, 4);
    lv_obj_add_flag(kw->toast_lbl, LV_OBJ_FLAG_HIDDEN);

    lv_obj_add_flag(kw->container, LV_OBJ_FLAG_HIDDEN);
    kw->visible = false;
}

#ifdef SCREEN_HAS_KEYLOG
void keylog_widget_refresh(struct keylog_widget *kw) {
    if (kw == NULL || kw->container == NULL || !kw->visible || kw->style >= KEYLOG_STYLE_COUNT) {
        return;
    }

    const struct keylog_style_spec *spec = &style_specs[kw->style];
#ifdef SCREEN_HAS_KEYLOG_CANVAS
    if (spec->is_canvas) {
        keylog_canvas_render(kw->canvas, kw->style, kw->dark_mode);
        return;
    }
#endif
#ifdef SCREEN_HAS_KEYLOG_LABEL
    const uint16_t total_cells = (uint16_t)spec->cols * spec->rows;

    uint16_t write_pos = total_cells;
    uint8_t last_tok_len = 0;
    uint16_t last_tok_cp[3] = {' ', ' ', ' '};

    k_mutex_lock(&keylog_mutex, K_FOREVER);
    uint16_t remaining = ring_count;
    uint16_t idx = ring_head;

    while (remaining > 0U && write_pos > 0U) {
        idx = (uint16_t)((idx + KEYLOG_RING_CAPACITY - 1U) % KEYLOG_RING_CAPACITY);
        remaining--;

        uint16_t cps[3];
        uint8_t len = format_event_codepoints(&ring_buf[idx], spec->symbolic, cps);

        if (last_tok_len == 0U) {
            last_tok_len = len;
            for (uint8_t k = 0; k < len; k++) {
                last_tok_cp[k] = cps[k];
            }
        }

        if (len <= write_pos) {
            write_pos -= len;
            for (uint8_t k = 0; k < len; k++) {
                cell_cp[write_pos + k] = cps[k];
            }
        } else {
            /* Partial oldest token at top-left edge: keep its trailing characters. */
            uint8_t skip = (uint8_t)(len - write_pos);
            for (uint8_t k = 0; k < write_pos; k++) {
                cell_cp[k] = cps[skip + k];
            }
            write_pos = 0;
        }
    }
    k_mutex_unlock(&keylog_mutex);

    while (write_pos > 0U) {
        write_pos--;
        cell_cp[write_pos] = ' ';
    }

    if (last_tok_len == 0U) {
        last_tok_len = 1U;
        last_tok_cp[0] = ' ';
    }

    /* Serialize flat grid with newlines after each row. */
    size_t out_pos = 0;
    for (uint8_t r = 0; r < spec->rows; r++) {
        uint16_t row_base = (uint16_t)r * spec->cols;
        for (uint8_t c = 0; c < spec->cols; c++) {
            out_pos = append_utf8(wall_text_buf, out_pos, KEYLOG_WALL_BUF_SIZE,
                                  cell_cp[row_base + c]);
        }
        if ((r + 1U) < spec->rows && (out_pos + 1U) < KEYLOG_WALL_BUF_SIZE) {
            wall_text_buf[out_pos++] = '\n';
        }
    }
    wall_text_buf[out_pos] = '\0';
    lv_label_set_text_static(kw->wall_lbl, wall_text_buf);

    /* Serialize and align bottom-right inverted cursor overlay. */
    size_t cur_pos = 0;
    for (uint8_t k = 0; k < last_tok_len; k++) {
        cur_pos = append_utf8(cursor_text_buf, cur_pos, KEYLOG_CURSOR_BUF_SZ, last_tok_cp[k]);
    }
    cursor_text_buf[cur_pos] = '\0';

    lv_coord_t cur_w = (lv_coord_t)last_tok_len * spec->char_w;
    lv_coord_t cur_h = spec->line_pitch;
    lv_coord_t cur_x =
        spec->grid_x + (lv_coord_t)(spec->cols - last_tok_len) * spec->char_w;
    lv_coord_t cur_y =
        spec->grid_y + (lv_coord_t)(spec->rows - 1U) * spec->line_pitch;

    lv_obj_set_pos(kw->cursor_lbl, cur_x, cur_y);
    lv_obj_set_size(kw->cursor_lbl, cur_w, cur_h);
    lv_label_set_text_static(kw->cursor_lbl, cursor_text_buf);
#else
    ARG_UNUSED(spec);
#endif /* SCREEN_HAS_KEYLOG_LABEL */
}

#ifdef SCREEN_ENABLE_BRAWL
static void brawl_idle_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    struct keylog_widget *kw = active_brawl_widget;
    if (kw == NULL || !kw->visible || kw->style != KEYLOG_STYLE_BRAWL) {
        keylog_canvas_brawl_reset_idle();
        return;
    }
    if (kw->anim_paused) {
        return;
    }

    uint32_t now_ms = (uint32_t)k_uptime_get();
    uint32_t last_ms = (uint32_t)atomic_get(&brawl_last_keydown_ms);
    uint32_t elapsed_ms = now_ms - last_ms;
    if (elapsed_ms + 15U < BRAWL_IDLE_TIMEOUT_MS) {
        uint32_t rem_ms = BRAWL_IDLE_TIMEOUT_MS - elapsed_ms;
        if (zmk_display_is_initialized()) {
            k_work_reschedule_for_queue(zmk_display_work_q(), &brawl_idle_work, K_MSEC(rem_ms));
        }
        return;
    }

    keylog_canvas_brawl_reset_idle();
    keylog_widget_refresh(kw);
}
#endif /* SCREEN_ENABLE_BRAWL */

void keylog_widget_enter(struct keylog_widget *kw, enum keylog_style_id style, bool dark_mode) {
    if (kw == NULL || kw->container == NULL || style >= KEYLOG_STYLE_COUNT) {
        return;
    }

    const struct keylog_style_spec *spec = &style_specs[style];
#ifdef SCREEN_ENABLE_BRAWL
    bool is_brawl = (style == KEYLOG_STYLE_BRAWL);
    k_work_cancel_delayable(&brawl_idle_work);
    active_brawl_widget = is_brawl ? kw : NULL;
#endif

    kw->style = style;
    kw->dark_mode = dark_mode;
    kw->visible = true;
#ifdef SCREEN_ENABLE_DANCING_BABY
    keylog_canvas_baby_set_active(style == KEYLOG_STYLE_DANCING_BABY);
#endif
#ifdef SCREEN_ENABLE_BRAWL
    keylog_canvas_brawl_set_active(is_brawl);
#endif

    apply_style_visuals(kw, spec);
    lv_obj_clear_flag(kw->container, LV_OBJ_FLAG_HIDDEN);
    keylog_widget_refresh(kw);
#ifdef SCREEN_ENABLE_DANCING_BABY
    sync_baby_timer(kw);
#endif
    show_toast(kw, spec->toast_text);
}

void keylog_widget_set_theme(struct keylog_widget *kw, bool dark_mode, bool show_theme_toast) {
    if (kw == NULL || kw->container == NULL || !kw->visible || kw->style >= KEYLOG_STYLE_COUNT) {
        return;
    }

    kw->dark_mode = dark_mode;
#ifdef SCREEN_ENABLE_DANCING_BABY
    /* Dancing Baby profile is locked to Dark Mode; ignore runtime theme toggles visually. */
    if (kw->style == KEYLOG_STYLE_DANCING_BABY) {
        return;
    }
#endif
    apply_style_visuals(kw, &style_specs[kw->style]);
    keylog_widget_refresh(kw);
    if (show_theme_toast) {
        show_toast(kw, dark_mode ? "DARK" : "LIGHT");
    }
}
#endif /* SCREEN_HAS_KEYLOG */

void keylog_widget_leave(struct keylog_widget *kw) {
    if (kw == NULL || kw->container == NULL) {
        return;
    }

    cancel_toast_timer(kw);
#ifdef SCREEN_ENABLE_DANCING_BABY
    stop_baby_timer(kw);
#endif
#ifdef SCREEN_ENABLE_BRAWL
    k_work_cancel_delayable(&brawl_idle_work);
    if (active_brawl_widget == kw) {
        active_brawl_widget = NULL;
    }
    keylog_canvas_brawl_set_active(false);
#endif
#ifdef SCREEN_ENABLE_DANCING_BABY
    keylog_canvas_baby_set_active(false);
#endif
    if (kw->toast_lbl != NULL) {
        lv_obj_add_flag(kw->toast_lbl, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_flag(kw->container, LV_OBJ_FLAG_HIDDEN);
    kw->visible = false;
}

#ifdef SCREEN_HAS_KEYLOG
void keylog_widget_set_paused(struct keylog_widget *kw, bool paused) {
    if (kw == NULL) {
        return;
    }
    kw->anim_paused = paused;
#ifdef SCREEN_ENABLE_DANCING_BABY
    sync_baby_timer(kw);
#endif

#ifdef SCREEN_ENABLE_BRAWL
    if (kw->style == KEYLOG_STYLE_BRAWL) {
        if (paused) {
            /* Suppress pending SPI redraw while Mouse layer or ZMK IDLE is active. */
            k_work_cancel_delayable(&brawl_idle_work);
        } else if (kw->visible && !keylog_canvas_brawl_is_idle()) {
            keylog_canvas_brawl_reset_idle();
            keylog_widget_refresh(kw);
        }
    }
#endif
}
#endif /* SCREEN_HAS_KEYLOG */

#if defined(SCREEN_HAS_PORTRAIT) || defined(SCREEN_HAS_PROCEDURAL)
static void apply_shared_canvas_visuals(struct keylog_widget *kw, bool dark_mode) {
    lv_color_t bg = dark_mode ? lv_color_black() : lv_color_white();
    lv_color_t fg = dark_mode ? lv_color_white() : lv_color_black();

    lv_obj_set_style_bg_color(kw->container, bg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(kw->container, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(kw->container, 0, LV_PART_MAIN);
#ifdef SCREEN_HAS_KEYLOG_LABEL
    lv_obj_add_flag(kw->wall_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(kw->cursor_lbl, LV_OBJ_FLAG_HIDDEN);
#endif
    if (kw->canvas != NULL) {
        lv_obj_clear_flag(kw->canvas, LV_OBJ_FLAG_HIDDEN);
    }

    lv_obj_set_style_bg_color(kw->toast_lbl, fg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(kw->toast_lbl, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_text_color(kw->toast_lbl, bg, LV_PART_MAIN);
    lv_obj_set_style_border_color(kw->toast_lbl, bg, LV_PART_MAIN);
    lv_obj_set_style_border_width(kw->toast_lbl, 1, LV_PART_MAIN);
    lv_obj_set_style_border_opa(kw->toast_lbl, LV_OPA_COVER, LV_PART_MAIN);
}
#endif /* SCREEN_HAS_PORTRAIT || SCREEN_HAS_PROCEDURAL */

#ifdef SCREEN_HAS_PORTRAIT
void keylog_widget_enter_portrait(struct keylog_widget *kw, const struct status_state *state,
                                  bool dark_mode) {
    if (kw == NULL || kw->container == NULL || state == NULL) {
        return;
    }

#ifdef SCREEN_ENABLE_BRAWL
    k_work_cancel_delayable(&brawl_idle_work);
    active_brawl_widget = NULL;
    keylog_canvas_brawl_set_active(false);
#endif
#ifdef SCREEN_ENABLE_DANCING_BABY
    stop_baby_timer(kw);
    keylog_canvas_baby_set_active(false);
#endif

#ifdef SCREEN_HAS_KEYLOG
    kw->style = KEYLOG_STYLE_COUNT;
#endif
    kw->dark_mode = dark_mode;
    kw->visible = true;
    apply_shared_canvas_visuals(kw, dark_mode);
    lv_obj_clear_flag(kw->container, LV_OBJ_FLAG_HIDDEN);
    keylog_canvas_render_portrait(kw->canvas, state, kw->dark_mode);
    show_toast(kw, SCREEN_TOAST_PORTRAIT);
}

void keylog_widget_refresh_portrait(struct keylog_widget *kw, const struct status_state *state) {
    if (kw == NULL || kw->canvas == NULL || !kw->visible || state == NULL) {
        return;
    }
    keylog_canvas_render_portrait(kw->canvas, state, kw->dark_mode);
}

void keylog_widget_set_portrait_theme(struct keylog_widget *kw, const struct status_state *state,
                                      bool dark_mode, bool show_theme_toast) {
    if (kw == NULL || kw->container == NULL || !kw->visible || state == NULL) {
        return;
    }
    kw->dark_mode = dark_mode;
    apply_shared_canvas_visuals(kw, dark_mode);
    keylog_canvas_render_portrait(kw->canvas, state, kw->dark_mode);
    if (show_theme_toast) {
        show_toast(kw, dark_mode ? "DARK" : "LIGHT");
    }
}
#endif /* SCREEN_HAS_PORTRAIT */

#ifdef SCREEN_HAS_PROCEDURAL
void keylog_widget_enter_procedural(struct keylog_widget *kw, uint8_t mode_id,
                                    const struct status_state *state, bool dark_mode, bool paused,
                                    const char *toast_text) {
    if (kw == NULL || kw->container == NULL || state == NULL) {
        return;
    }

#ifdef SCREEN_ENABLE_BRAWL
    k_work_cancel_delayable(&brawl_idle_work);
    active_brawl_widget = NULL;
    keylog_canvas_brawl_set_active(false);
#endif
#ifdef SCREEN_ENABLE_DANCING_BABY
    stop_baby_timer(kw);
    keylog_canvas_baby_set_active(false);
#endif
#ifdef SCREEN_HAS_KEYLOG
    kw->style = KEYLOG_STYLE_COUNT;
#endif

    bool effective_dark = (mode_id == (uint8_t)PROC_MODE_FALLING_SAND) ? true : dark_mode;
    kw->dark_mode = dark_mode;
    kw->visible = true;
    apply_shared_canvas_visuals(kw, effective_dark);
    lv_obj_clear_flag(kw->container, LV_OBJ_FLAG_HIDDEN);
    procedural_enter(kw->canvas, (enum procedural_mode_id)mode_id, state, dark_mode, paused);
    if (toast_text != NULL && toast_text[0] != '\0') {
        show_toast(kw, toast_text);
    }
}

void keylog_widget_leave_procedural(struct keylog_widget *kw) {
    procedural_leave();
    keylog_widget_leave(kw);
}

bool keylog_widget_toggle_procedural_theme(struct keylog_widget *kw, bool dark_mode,
                                           bool show_theme_toast) {
    if (kw == NULL || kw->container == NULL || !kw->visible) {
        return false;
    }
    enum procedural_theme_result res = procedural_handle_toggle_theme(dark_mode);
    if (res == PROC_THEME_REPURPOSED) {
        /* Active mode (e.g., falling_sand) repurposed &toggle_theme as wind-gust clear. */
        return false;
    }
    kw->dark_mode = dark_mode;
    apply_shared_canvas_visuals(kw, dark_mode);
    if (show_theme_toast) {
        if (res == PROC_THEME_RESET) {
            show_toast(kw, "RESET");
        } else {
            show_toast(kw, dark_mode ? "DARK" : "LIGHT");
        }
    }
    return true;
}
#endif /* SCREEN_HAS_PROCEDURAL */

#endif /* SCREEN_HAS_KEYLOG_WIDGET */
