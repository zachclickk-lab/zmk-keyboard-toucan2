/*
 * Shared 1-bit LVGL v8 canvas renderer and 6 live-typing canvas styles
 * for Toucan 2's 144x168 Sharp MIP central display.
 *
 * Uses a single static 1-bit indexed buffer (~3 KB RAM) reused across all 6
 * styles, strictly event-driven on key-down, profile switch, or theme toggle
 * (zero polling timers).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include "keylog_canvas.h"
#ifdef SCREEN_ENABLE_BRAWL
#include "../assets/brawl_frames.h"
#endif
#ifdef SCREEN_ENABLE_DANCING_BABY
#include "../assets/dancing_baby_frames.h"
#endif
#if defined(SCREEN_HAS_RING_CANVAS) || defined(SCREEN_ENABLE_DANCING_BABY)
#include "../assets/keylog_fonts.h"
#endif
#ifdef SCREEN_HAS_PORTRAIT
#include "../assets/portrait_status.h"
#endif
#include "util.h"

#ifdef SCREEN_HAS_SHARED_CANVAS

#define CANVAS_W             SCREEN_WIDTH
#define CANVAS_H             SCREEN_HEIGHT
#define CANVAS_STRIDE        ((CANVAS_W + 7U) / 8U) /* 18 bytes/row */
#define CANVAS_PALETTE_BYTES (2U * sizeof(lv_color32_t))

/* Single static 1-bit buffer shared by all active canvas profiles (~3,032 B). */
static LV_ATTRIBUTE_MEM_ALIGN uint8_t
    keylog_canvas_buf[LV_CANVAS_BUF_SIZE_INDEXED_1BIT(CANVAS_W, CANVAS_H)];

#ifdef SCREEN_ENABLE_RECEDE
/* ---------------------------------------------------------------------------
 * Compact 3x5 (in 4x6 cell) 1-bit bitmap table strictly for RECEDE top band.
 * 64 ASCII + 9 symbol glyphs (~144 B Flash). Lowercase a-z folds to A-Z.
 * --------------------------------------------------------------------------- */
#define G3X5(r0, r1, r2, r3, r4)                                                                   \
    ((uint16_t)((((uint16_t)(r0) & 7U) << 12) | (((uint16_t)(r1) & 7U) << 9) |                     \
                (((uint16_t)(r2) & 7U) << 6) | (((uint16_t)(r3) & 7U) << 3) |                      \
                ((uint16_t)(r4) & 7U)))

static const uint16_t font_3x5_ascii[64] = {
    G3X5(0, 0, 0, 0, 0), /* 0x20 ' ' */
    G3X5(2, 2, 2, 0, 2), /* 0x21 '!' */
    G3X5(5, 5, 0, 0, 0), /* 0x22 '"' */
    G3X5(5, 7, 5, 7, 5), /* 0x23 '#' */
    G3X5(3, 6, 2, 3, 6), /* 0x24 '$' */
    G3X5(5, 1, 2, 4, 5), /* 0x25 '%' */
    G3X5(2, 5, 2, 5, 3), /* 0x26 '&' */
    G3X5(2, 2, 0, 0, 0), /* 0x27 ''' */
    G3X5(1, 2, 2, 2, 1), /* 0x28 '(' */
    G3X5(4, 2, 2, 2, 4), /* 0x29 ')' */
    G3X5(0, 5, 2, 5, 0), /* 0x2A '*' */
    G3X5(0, 2, 7, 2, 0), /* 0x2B '+' */
    G3X5(0, 0, 0, 2, 4), /* 0x2C ',' */
    G3X5(0, 0, 7, 0, 0), /* 0x2D '-' */
    G3X5(0, 0, 0, 0, 2), /* 0x2E '.' */
    G3X5(1, 1, 2, 4, 4), /* 0x2F '/' */
    G3X5(7, 5, 5, 5, 7), /* 0x30 '0' */
    G3X5(2, 6, 2, 2, 7), /* 0x31 '1' */
    G3X5(7, 1, 7, 4, 7), /* 0x32 '2' */
    G3X5(7, 1, 3, 1, 7), /* 0x33 '3' */
    G3X5(5, 5, 7, 1, 1), /* 0x34 '4' */
    G3X5(7, 4, 7, 1, 7), /* 0x35 '5' */
    G3X5(7, 4, 7, 5, 7), /* 0x36 '6' */
    G3X5(7, 1, 2, 2, 2), /* 0x37 '7' */
    G3X5(7, 5, 7, 5, 7), /* 0x38 '8' */
    G3X5(7, 5, 7, 1, 7), /* 0x39 '9' */
    G3X5(0, 2, 0, 2, 0), /* 0x3A ':' */
    G3X5(0, 2, 0, 2, 4), /* 0x3B ';' */
    G3X5(1, 2, 4, 2, 1), /* 0x3C '<' */
    G3X5(0, 7, 0, 7, 0), /* 0x3D '=' */
    G3X5(4, 2, 1, 2, 4), /* 0x3E '>' */
    G3X5(7, 1, 3, 0, 2), /* 0x3F '?' */
    G3X5(7, 5, 7, 4, 7), /* 0x40 '@' */
    G3X5(2, 5, 7, 5, 5), /* 0x41 'A' */
    G3X5(6, 5, 6, 5, 6), /* 0x42 'B' */
    G3X5(3, 4, 4, 4, 3), /* 0x43 'C' */
    G3X5(6, 5, 5, 5, 6), /* 0x44 'D' */
    G3X5(7, 4, 6, 4, 7), /* 0x45 'E' */
    G3X5(7, 4, 6, 4, 4), /* 0x46 'F' */
    G3X5(3, 4, 5, 5, 3), /* 0x47 'G' */
    G3X5(5, 5, 7, 5, 5), /* 0x48 'H' */
    G3X5(7, 2, 2, 2, 7), /* 0x49 'I' */
    G3X5(1, 1, 1, 5, 7), /* 0x4A 'J' */
    G3X5(5, 5, 6, 5, 5), /* 0x4B 'K' */
    G3X5(4, 4, 4, 4, 7), /* 0x4C 'L' */
    G3X5(5, 7, 7, 5, 5), /* 0x4D 'M' */
    G3X5(5, 7, 7, 7, 5), /* 0x4E 'N' */
    G3X5(7, 5, 5, 5, 7), /* 0x4F 'O' */
    G3X5(6, 5, 6, 4, 4), /* 0x50 'P' */
    G3X5(7, 5, 5, 7, 1), /* 0x51 'Q' */
    G3X5(6, 5, 6, 5, 5), /* 0x52 'R' */
    G3X5(3, 4, 2, 1, 6), /* 0x53 'S' */
    G3X5(7, 2, 2, 2, 2), /* 0x54 'T' */
    G3X5(5, 5, 5, 5, 7), /* 0x55 'U' */
    G3X5(5, 5, 5, 5, 2), /* 0x56 'V' */
    G3X5(5, 5, 7, 7, 5), /* 0x57 'W' */
    G3X5(5, 5, 2, 5, 5), /* 0x58 'X' */
    G3X5(5, 5, 2, 2, 2), /* 0x59 'Y' */
    G3X5(7, 1, 2, 4, 7), /* 0x5A 'Z' */
    G3X5(3, 2, 2, 2, 3), /* 0x5B '[' */
    G3X5(4, 4, 2, 1, 1), /* 0x5C '\' */
    G3X5(6, 2, 2, 2, 6), /* 0x5D ']' */
    G3X5(2, 5, 0, 0, 0), /* 0x5E '^' */
    G3X5(0, 0, 0, 0, 7), /* 0x5F '_' */
};

static uint16_t lookup_3x5_glyph(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') {
        cp = cp - 'a' + 'A';
    }
    if (cp >= 0x20U && cp <= 0x5FU) {
        return font_3x5_ascii[cp - 0x20U];
    }
    switch (cp) {
    case '`':
        return G3X5(4, 2, 0, 0, 0);
    case '{':
        return G3X5(1, 2, 6, 2, 1);
    case '|':
        return G3X5(2, 2, 2, 2, 2);
    case '}':
        return G3X5(4, 2, 3, 2, 4);
    case '~':
        return G3X5(0, 2, 5, 0, 0);
    case 0x00B7U: /* '·' Space */
        return G3X5(0, 0, 2, 0, 0);
    case 0x21B5U: /* '↵' Enter */
        return G3X5(1, 1, 5, 7, 2);
    case 0x00ABU: /* '«' Backspace */
        return G3X5(0, 3, 6, 3, 0);
    case 0x21E5U: /* '⇥' Tab */
        return G3X5(1, 3, 7, 3, 1);
    default:
        return G3X5(7, 1, 3, 0, 2); /* '?' */
    }
}
#endif /* SCREEN_ENABLE_RECEDE */

/* ---------------------------------------------------------------------------
 * Shared 1-bit drawing primitives
 * --------------------------------------------------------------------------- */

void keylog_canvas_clear(lv_obj_t *canvas, bool dark_mode) {
    if (canvas != NULL) {
        lv_color_t bg = dark_mode ? lv_color_black() : lv_color_white();
        lv_color_t fg = dark_mode ? lv_color_white() : lv_color_black();
        lv_canvas_set_palette(canvas, 0, bg);
        lv_canvas_set_palette(canvas, 1, fg);
    }
    memset(&keylog_canvas_buf[CANVAS_PALETTE_BYTES], 0x00, CANVAS_STRIDE * CANVAS_H);
}

void keylog_canvas_draw_pixel(int16_t x, int16_t y, bool on) {
    if (x < 0 || x >= CANVAS_W || y < 0 || y >= CANVAS_H) {
        return;
    }
    uint8_t *byte =
        &keylog_canvas_buf[CANVAS_PALETTE_BYTES + (size_t)y * CANVAS_STRIDE + ((size_t)x >> 3)];
    uint8_t mask = (uint8_t)(0x80U >> (x & 7));
    if (on) {
        *byte |= mask;
    } else {
        *byte &= (uint8_t)(~mask);
    }
}

void keylog_canvas_draw_hline(int16_t x, int16_t y, int16_t w, bool on) {
    if (y < 0 || y >= CANVAS_H || w <= 0) {
        return;
    }
    int16_t x0 = (x < 0) ? 0 : x;
    int16_t x1 = x + w;
    if (x1 > CANVAS_W) {
        x1 = CANVAS_W;
    }
    for (int16_t cx = x0; cx < x1; cx++) {
        keylog_canvas_draw_pixel(cx, y, on);
    }
}

void keylog_canvas_draw_vline(int16_t x, int16_t y, int16_t h, bool on) {
    if (x < 0 || x >= CANVAS_W || h <= 0) {
        return;
    }
    int16_t y0 = (y < 0) ? 0 : y;
    int16_t y1 = y + h;
    if (y1 > CANVAS_H) {
        y1 = CANVAS_H;
    }
    for (int16_t cy = y0; cy < y1; cy++) {
        keylog_canvas_draw_pixel(x, cy, on);
    }
}

void keylog_canvas_draw_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on) {
    if (w <= 0 || h <= 0) {
        return;
    }
    keylog_canvas_draw_hline(x, y, w, on);
    if (h > 1) {
        keylog_canvas_draw_hline(x, (int16_t)(y + h - 1), w, on);
    }
    if (h > 2) {
        keylog_canvas_draw_vline(x, (int16_t)(y + 1), (int16_t)(h - 2), on);
        if (w > 1) {
            keylog_canvas_draw_vline((int16_t)(x + w - 1), (int16_t)(y + 1), (int16_t)(h - 2), on);
        }
    }
}

void keylog_canvas_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on) {
    if (w <= 0 || h <= 0) {
        return;
    }
    int16_t y0 = (y < 0) ? 0 : y;
    int16_t y1 = y + h;
    if (y1 > CANVAS_H) {
        y1 = CANVAS_H;
    }
    for (int16_t cy = y0; cy < y1; cy++) {
        keylog_canvas_draw_hline(x, cy, w, on);
    }
}

void keylog_canvas_save_rows_1bit(uint8_t *dst, int16_t y_start, int16_t row_count) {
    if (dst == NULL || y_start < 0 || row_count <= 0 || (y_start + row_count) > CANVAS_H) {
        return;
    }
    size_t offset = CANVAS_PALETTE_BYTES + (size_t)y_start * CANVAS_STRIDE;
    memcpy(dst, &keylog_canvas_buf[offset], (size_t)row_count * CANVAS_STRIDE);
}

void keylog_canvas_restore_rows_1bit(const uint8_t *src, int16_t y_start, int16_t row_count) {
    if (src == NULL || y_start < 0 || row_count <= 0 || (y_start + row_count) > CANVAS_H) {
        return;
    }
    size_t offset = CANVAS_PALETTE_BYTES + (size_t)y_start * CANVAS_STRIDE;
    memcpy(&keylog_canvas_buf[offset], src, (size_t)row_count * CANVAS_STRIDE);
}

void keylog_canvas_draw_glyph(const lv_font_t *font, int16_t x, int16_t y, uint32_t cp,
                              uint8_t scale, bool inverted) {
    if (font == NULL) {
        return;
    }
    if (scale < 1U) {
        scale = 1U;
    } else if (scale > 3U) {
        scale = 3U;
    }

    lv_font_glyph_dsc_t dsc;
    if (!lv_font_get_glyph_dsc(font, &dsc, cp, 0)) {
        return;
    }
    const uint8_t *bmp = lv_font_get_glyph_bitmap(font, cp);
    if (bmp == NULL || dsc.box_w == 0U || dsc.box_h == 0U) {
        return;
    }

    int16_t y_ofs =
        (int16_t)font->line_height - (int16_t)font->base_line - (int16_t)dsc.box_h - dsc.ofs_y;
    int16_t base_x = (int16_t)(x + (int16_t)dsc.ofs_x * (int16_t)scale);
    int16_t base_y = (int16_t)(y + y_ofs * (int16_t)scale);
    bool ink = !inverted;

    uint32_t bit_idx = 0;
    for (uint16_t gy = 0; gy < dsc.box_h; gy++) {
        for (uint16_t gx = 0; gx < dsc.box_w; gx++) {
            bool set = (bmp[bit_idx >> 3] & (uint8_t)(0x80U >> (bit_idx & 7U))) != 0U;
            bit_idx++;
            if (set) {
                if (scale == 1U) {
                    keylog_canvas_draw_pixel((int16_t)(base_x + (int16_t)gx),
                                             (int16_t)(base_y + (int16_t)gy), ink);
                } else {
                    keylog_canvas_fill_rect((int16_t)(base_x + (int16_t)gx * (int16_t)scale),
                                            (int16_t)(base_y + (int16_t)gy * (int16_t)scale),
                                            (int16_t)scale, (int16_t)scale, ink);
                }
            }
        }
    }
}

#ifdef SCREEN_ENABLE_RECEDE
static void draw_glyph_4x6(int16_t x, int16_t y, uint32_t cp, bool inverted) {
    uint16_t bits = lookup_3x5_glyph(cp);
    bool ink = !inverted;
    for (int16_t gy = 0; gy < 5; gy++) {
        for (int16_t gx = 0; gx < 3; gx++) {
            uint8_t shift = (uint8_t)(14 - (gy * 3 + gx));
            if (((bits >> shift) & 1U) != 0U) {
                keylog_canvas_draw_pixel((int16_t)(x + gx), (int16_t)(y + gy), ink);
            }
        }
    }
}
#endif /* SCREEN_ENABLE_RECEDE */

#if defined(SCREEN_ENABLE_BADGES) || defined(SCREEN_ENABLE_CAD_HERO) || defined(SCREEN_ENABLE_CADENCE)
static void draw_str_6x8(int16_t x, int16_t y, const char *s, uint8_t scale, bool inverted) {
    int16_t cx = x;
    int16_t step = (int16_t)(6 * scale);
    while (*s != '\0') {
        keylog_canvas_draw_glyph(&keylog_font_6x8, cx, y, (uint8_t)(*s), scale, inverted);
        cx = (int16_t)(cx + step);
        s++;
    }
}
#endif

/* ---------------------------------------------------------------------------
 * Token formatting helpers shared across canvas styles
 * --------------------------------------------------------------------------- */

#if defined(SCREEN_ENABLE_BADGES) || defined(SCREEN_ENABLE_CAD_HERO)
static const char *event_badge_label(const struct keylog_event *ev) {
    switch (ev->kind) {
    case KEYLOG_TOK_SPACE:
        return "SPC";
    case KEYLOG_TOK_ENTER:
        return "RET";
    case KEYLOG_TOK_BSPC:
        return "BSP";
    case KEYLOG_TOK_TAB:
        return "TAB";
    case KEYLOG_TOK_ESC:
        return "ESC";
    case KEYLOG_TOK_DEL:
        return "DEL";
    case KEYLOG_TOK_CTRL:
        return "CTL";
    case KEYLOG_TOK_ALT:
        return "ALT";
    case KEYLOG_TOK_GUI:
        return "GUI";
    case KEYLOG_TOK_UP:
        return "UP";
    case KEYLOG_TOK_DOWN:
        return "DN";
    case KEYLOG_TOK_LEFT:
        return "LT";
    case KEYLOG_TOK_RIGHT:
        return "RT";
    default:
        return "?";
    }
}
#endif

#if defined(SCREEN_ENABLE_RECEDE) || defined(SCREEN_ENABLE_CAD_HERO) || defined(SCREEN_ENABLE_CADENCE)
static uint16_t event_to_symbol_cp(const struct keylog_event *ev) {
    if (ev->kind == KEYLOG_TOK_CHAR) {
        return (uint8_t)ev->ch;
    }
    switch (ev->kind) {
    case KEYLOG_TOK_SPACE:
        return 0x00B7U; /* '·' */
    case KEYLOG_TOK_ENTER:
        return 0x21B5U; /* '↵' */
    case KEYLOG_TOK_BSPC:
        return 0x00ABU; /* '«' */
    case KEYLOG_TOK_TAB:
        return 0x21E5U; /* '⇥' */
    case KEYLOG_TOK_DEL:
        return 'x';
    case KEYLOG_TOK_ESC:
    case KEYLOG_TOK_UP:
        return '^';
    case KEYLOG_TOK_DOWN:
        return 'v';
    case KEYLOG_TOK_LEFT:
        return '<';
    case KEYLOG_TOK_RIGHT:
        return '>';
    case KEYLOG_TOK_CTRL:
        return 'C';
    case KEYLOG_TOK_ALT:
        return 'A';
    case KEYLOG_TOK_GUI:
        return 'G';
    default:
        return '?';
    }
}
#endif

/* ---------------------------------------------------------------------------
 * Shared scratch union (keeps display workqueue stack usage flat)
 * --------------------------------------------------------------------------- */
#ifdef SCREEN_ENABLE_RECEDE
#define RECEDE_COLS       23U
#define RECEDE_BOT_ROWS   2U
#define RECEDE_MID_ROWS   7U
#define RECEDE_TOP_ROWS   11U
#define RECEDE_MAX_LINES  (RECEDE_BOT_ROWS + RECEDE_MID_ROWS + RECEDE_TOP_ROWS) /* 20 lines */

struct recede_line {
    uint8_t len;
    uint16_t cps[RECEDE_COLS];
};
#endif

#ifdef SCREEN_ENABLE_CADENCE
#define CADENCE_MAX_ROWS  18U
#define CADENCE_CHUNK_MAX 9U

struct cadence_row {
    uint16_t avg_ms;
    uint8_t len;
    uint16_t cps[CADENCE_CHUNK_MAX];
};
#endif

#ifdef SCREEN_ENABLE_CRAWL
#define CRAWL_COLS        16U
#define CRAWL_MAX_LINES   24U
#define CRAWL_TEXT_MAX    384U

struct crawl_line {
    uint8_t len;
    char ch[CRAWL_COLS];
};

struct crawl_scratch {
    struct crawl_line lines[CRAWL_MAX_LINES];
    char text[CRAWL_TEXT_MAX];
};
#endif

#if defined(SCREEN_ENABLE_RECEDE) || defined(SCREEN_ENABLE_CADENCE) || defined(SCREEN_ENABLE_CRAWL)
static union {
#ifdef SCREEN_ENABLE_RECEDE
    struct recede_line recede_lines[RECEDE_MAX_LINES];
#endif
#ifdef SCREEN_ENABLE_CADENCE
    struct cadence_row cadence_rows[CADENCE_MAX_ROWS];
#endif
#ifdef SCREEN_ENABLE_CRAWL
    struct crawl_scratch crawl;
#endif
} canvas_scratch;
#endif

#ifdef SCREEN_ENABLE_BADGES
/* ---------------------------------------------------------------------------
 * Canvas Style 1 — Inverted Inline Token Badges ("BADGES")
 * --------------------------------------------------------------------------- */
static void render_badges(uint16_t count) {
    keylog_canvas_draw_rect(0, 0, CANVAS_W, CANVAS_H, true);

    const int16_t content_x = 3;
    const int16_t content_y = 4;
    const int16_t content_w = 138;
    const int16_t row_pitch = 10; /* 9px tall inverted badge + 1px gap */
    const uint16_t max_rows = 16U;

    /* Pass 1: count wrapped lines including trailing 1-cell cursor. */
    int16_t cur_x = 0;
    uint16_t cur_line = 0;
    for (uint16_t i = 0; i < count; i++) {
        const struct keylog_event *ev = keylog_ring_get_oldest_locked(i);
        int16_t item_w;
        int16_t adv_w;
        if (ev->kind == KEYLOG_TOK_CHAR) {
            item_w = 6;
            adv_w = 6;
        } else {
            size_t len = strlen(event_badge_label(ev));
            item_w = (int16_t)(len * 6U + 1U);
            adv_w = (int16_t)(item_w + 1);
        }
        if (cur_x > 0 && (cur_x + item_w) > content_w) {
            cur_x = 0;
            cur_line++;
        }
        cur_x = (int16_t)(cur_x + adv_w);
    }
    if (cur_x > 0 && (cur_x + 6) > content_w) {
        cur_x = 0;
        cur_line++;
    }

    uint16_t total_lines = (uint16_t)(cur_line + 1U);
    uint16_t start_line = (total_lines > max_rows) ? (uint16_t)(total_lines - max_rows) : 0U;

    /* Pass 2: render visible lines. */
    cur_x = 0;
    cur_line = 0;
    for (uint16_t i = 0; i < count; i++) {
        const struct keylog_event *ev = keylog_ring_get_oldest_locked(i);
        if (ev->kind == KEYLOG_TOK_CHAR) {
            if (cur_x > 0 && (cur_x + 6) > content_w) {
                cur_x = 0;
                cur_line++;
            }
            if (cur_line >= start_line && (cur_line - start_line) < max_rows) {
                int16_t draw_x = (int16_t)(content_x + cur_x);
                int16_t draw_y =
                    (int16_t)(content_y + (int16_t)(cur_line - start_line) * row_pitch + 1);
                keylog_canvas_draw_glyph(&keylog_font_6x8, draw_x, draw_y, (uint8_t)ev->ch, 1U,
                                         false);
            }
            cur_x = (int16_t)(cur_x + 6);
        } else {
            const char *lbl = event_badge_label(ev);
            size_t len = strlen(lbl);
            int16_t badge_w = (int16_t)(len * 6U + 1U); /* 1px L/R pad around (len*6-1)px text */
            if (cur_x > 0 && (cur_x + badge_w) > content_w) {
                cur_x = 0;
                cur_line++;
            }
            if (cur_line >= start_line && (cur_line - start_line) < max_rows) {
                int16_t draw_x = (int16_t)(content_x + cur_x);
                int16_t draw_y =
                    (int16_t)(content_y + (int16_t)(cur_line - start_line) * row_pitch);
                keylog_canvas_fill_rect(draw_x, draw_y, badge_w, 9, true);
                draw_str_6x8((int16_t)(draw_x + 1), (int16_t)(draw_y + 1), lbl, 1U, true);
            }
            cur_x = (int16_t)(cur_x + badge_w + 1);
        }
    }

    if (cur_x > 0 && (cur_x + 6) > content_w) {
        cur_x = 0;
        cur_line++;
    }
    if (cur_line >= start_line && (cur_line - start_line) < max_rows) {
        int16_t draw_x = (int16_t)(content_x + cur_x);
        int16_t draw_y = (int16_t)(content_y + (int16_t)(cur_line - start_line) * row_pitch);
        keylog_canvas_fill_rect(draw_x, draw_y, 6, 9, true);
    }
}
#endif /* SCREEN_ENABLE_BADGES */

#ifdef SCREEN_ENABLE_RECEDE
/* ---------------------------------------------------------------------------
 * Canvas Style 2 — Perspective Receding History ("RECEDE")
 * Seamless vertical upward line-by-line scroll with no band dividers:
 *   - Bottom band (2 lines, 6x12): left-aligned active typing + previous line
 *   - Middle band (7 lines, 6x8): horizontally centered receding lines
 *   - Top band   (11 lines, 4x6): horizontally centered vanishing-point lines
 * --------------------------------------------------------------------------- */
static void render_recede(uint16_t count) {
    keylog_canvas_draw_rect(0, 0, CANVAS_W, CANVAS_H, true);

    struct recede_line *lines = canvas_scratch.recede_lines;
    uint8_t head = 0;
    uint8_t stored = 0;

    struct recede_line cur;
    cur.len = 0;

    for (uint16_t i = 0; i < count; i++) {
        const struct keylog_event *ev = keylog_ring_get_oldest_locked(i);
        uint16_t cp = event_to_symbol_cp(ev);

        if (cur.len >= RECEDE_COLS) {
            lines[head] = cur;
            head = (uint8_t)((head + 1U) % RECEDE_MAX_LINES);
            if (stored < RECEDE_MAX_LINES) {
                stored++;
            }
            cur.len = 0;
        }

        cur.cps[cur.len++] = cp;

        if (ev->kind == KEYLOG_TOK_ENTER || cur.len >= RECEDE_COLS) {
            lines[head] = cur;
            head = (uint8_t)((head + 1U) % RECEDE_MAX_LINES);
            if (stored < RECEDE_MAX_LINES) {
                stored++;
            }
            cur.len = 0;
        }
    }

    /* Push the active bottom line (even if empty, so the cursor sits at left margin). */
    lines[head] = cur;
    head = (uint8_t)((head + 1U) % RECEDE_MAX_LINES);
    if (stored < RECEDE_MAX_LINES) {
        stored++;
    }

    /* Render from newest (age 0, bottom) to oldest (age stored-1, top). */
    for (uint8_t age = 0; age < stored; age++) {
        uint8_t idx = (uint8_t)((head + RECEDE_MAX_LINES - 1U - age) % RECEDE_MAX_LINES);
        const struct recede_line *line = &lines[idx];

        if (age < RECEDE_BOT_ROWS) {
            int16_t gy = (age == 0U) ? 152 : 138;
            int16_t gx = 3;
            for (uint8_t k = 0; k < line->len; k++) {
                keylog_canvas_draw_glyph(&keylog_font_6x12, (int16_t)(gx + (int16_t)k * 6), gy,
                                         line->cps[k], 1U, false);
            }
            if (age == 0U && line->len < RECEDE_COLS) {
                keylog_canvas_fill_rect((int16_t)(gx + (int16_t)line->len * 6), gy, 6, 12, true);
            }
        } else if (age < (uint8_t)(RECEDE_BOT_ROWS + RECEDE_MID_ROWS)) {
            uint8_t mid_age = (uint8_t)(age - RECEDE_BOT_ROWS);
            int16_t gy = (int16_t)(127 - (int16_t)mid_age * 9);
            int16_t line_w = (int16_t)((int16_t)line->len * 6);
            int16_t gx = (int16_t)((CANVAS_W - line_w) / 2);
            for (uint8_t k = 0; k < line->len; k++) {
                keylog_canvas_draw_glyph(&keylog_font_6x8, (int16_t)(gx + (int16_t)k * 6), gy,
                                         line->cps[k], 1U, false);
            }
        } else {
            uint8_t top_age = (uint8_t)(age - RECEDE_BOT_ROWS - RECEDE_MID_ROWS);
            int16_t gy = (int16_t)(64 - (int16_t)top_age * 6);
            int16_t line_w = (line->len > 0U) ? (int16_t)((int16_t)line->len * 4 - 1) : 0;
            int16_t gx = (int16_t)((CANVAS_W - line_w) / 2);
            for (uint8_t k = 0; k < line->len; k++) {
                draw_glyph_4x6((int16_t)(gx + (int16_t)k * 4), gy, line->cps[k], false);
            }
        }
    }
}
#endif /* SCREEN_ENABLE_RECEDE */

#ifdef SCREEN_ENABLE_CAD_HERO
/* ---------------------------------------------------------------------------
 * Profile 13 — Split-Hero CAD Readout ("CAD HERO")
 * Top ~65% (108px): dense 6x8 symbolic wall (23x13 = 299 cells)
 * Bottom ~35% (60px): framed 2x-3x hero keycap box + LAST / INT / WPM readout
 * --------------------------------------------------------------------------- */
static void render_cad_hero(uint16_t count) {
    keylog_canvas_draw_rect(0, 0, CANVAS_W, CANVAS_H, true);
    keylog_canvas_draw_hline(0, 108, CANVAS_W, true);

    const uint16_t cols = 23U;
    const uint16_t rows = 13U;
    const uint16_t total_cells = (uint16_t)(cols * rows);
    uint16_t limit = (count < total_cells) ? count : total_cells;

    for (uint16_t rev = 0; rev < limit; rev++) {
        const struct keylog_event *ev = keylog_ring_get_newest_locked(rev);
        uint16_t cp = event_to_symbol_cp(ev);
        uint16_t pos = (uint16_t)(total_cells - 1U - rev);
        uint16_t r = pos / cols;
        uint16_t c = pos % cols;
        int16_t gx = (int16_t)(3 + (int16_t)c * 6);
        int16_t gy = (int16_t)(2 + (int16_t)r * 8);
        if (rev == 0U) {
            keylog_canvas_fill_rect(gx, gy, 6, 8, true);
            keylog_canvas_draw_glyph(&keylog_font_6x8, gx, gy, cp, 1U, true);
        } else {
            keylog_canvas_draw_glyph(&keylog_font_6x8, gx, gy, cp, 1U, false);
        }
    }

    /* Framed CAD hero keycap box on bottom-left. */
    const int16_t box_x = 5;
    const int16_t box_y = 114;
    const int16_t box_w = 52;
    const int16_t box_h = 48;
    keylog_canvas_draw_rect(box_x, box_y, box_w, box_h, true);
    keylog_canvas_draw_rect((int16_t)(box_x + 2), (int16_t)(box_y + 2), (int16_t)(box_w - 4),
                            (int16_t)(box_h - 4), true);

    char last_tok[6] = "---";
    uint16_t last_delta = 0;
    bool has_delta = false;

    if (count > 0U) {
        const struct keylog_event *latest = keylog_ring_get_newest_locked(0U);
        last_delta = latest->delta_ms;
        has_delta = (count > 1U && latest->delta_ms > 0U);

        if (latest->kind == KEYLOG_TOK_CHAR) {
            last_tok[0] = latest->ch;
            last_tok[1] = '\0';
            /* Single character rendered at crisp 3x scale (15x21px). */
            int16_t tx = (int16_t)(box_x + (box_w - 15) / 2);
            int16_t ty = (int16_t)(box_y + (box_h - 21) / 2);
            keylog_canvas_draw_glyph(&keylog_font_6x8, tx, ty, (uint8_t)latest->ch, 3U, false);
        } else {
            const char *lbl = event_badge_label(latest);
            size_t len = strlen(lbl);
            snprintf(last_tok, sizeof(last_tok), "%s", lbl);
            /* Multi-char control token rendered at crisp 2x scale. */
            int16_t text_w = (int16_t)((len * 6U - 1U) * 2U);
            int16_t tx = (int16_t)(box_x + (box_w - text_w) / 2);
            int16_t ty = (int16_t)(box_y + (box_h - 14) / 2);
            draw_str_6x8(tx, ty, lbl, 2U, false);
        }
    } else {
        int16_t tx = (int16_t)(box_x + (box_w - 15) / 2);
        int16_t ty = (int16_t)(box_y + (box_h - 21) / 2);
        keylog_canvas_draw_glyph(&keylog_font_6x8, tx, ty, '-', 3U, false);
    }

    /* Rolling burst WPM from the last 8 keypress intervals. */
    uint32_t sum_ms = 0;
    uint8_t samples = 0;
    uint16_t inspect = (count < 8U) ? count : 8U;
    for (uint16_t rev = 0; rev < inspect; rev++) {
        const struct keylog_event *ev = keylog_ring_get_newest_locked(rev);
        if (ev->delta_ms > 0U) {
            sum_ms += ev->delta_ms;
            samples++;
        }
    }
    uint32_t wpm = 0;
    if (samples > 0U && sum_ms > 0U) {
        wpm = ((uint32_t)samples * 12000U) / sum_ms;
        if (wpm > 999U) {
            wpm = 999U;
        }
    }

    char line_buf[18];
    snprintf(line_buf, sizeof(line_buf), "LAST: %s", last_tok);
    draw_str_6x8(62, 118, line_buf, 1U, false);

    if (has_delta) {
        snprintf(line_buf, sizeof(line_buf), "INT: %ums", (unsigned int)last_delta);
    } else {
        snprintf(line_buf, sizeof(line_buf), "INT: ---ms");
    }
    draw_str_6x8(62, 134, line_buf, 1U, false);

    snprintf(line_buf, sizeof(line_buf), "WPM: %u", (unsigned int)wpm);
    draw_str_6x8(62, 150, line_buf, 1U, false);
}
#endif /* SCREEN_ENABLE_CAD_HERO */

#ifdef SCREEN_ENABLE_CADENCE
/* ---------------------------------------------------------------------------
 * Canvas Style 4 — Cadence / Rhythm Ticker ("CADENCE")
 * Vertical divider at x = 34; left speed bar (0..32px), right "<XXX>ms | <chunk>"
 * --------------------------------------------------------------------------- */
static void render_cadence(uint16_t count) {
    keylog_canvas_draw_rect(0, 0, CANVAS_W, CANVAS_H, true);
    keylog_canvas_draw_vline(34, 1, CANVAS_H - 2, true);

    struct cadence_row *rows = canvas_scratch.cadence_rows;
    uint8_t row_head = 0;
    uint8_t row_count = 0;

    struct cadence_row cur;
    memset(&cur, 0, sizeof(cur));
    uint32_t cur_ms_sum = 0;
    uint8_t cur_ms_n = 0;

    for (uint16_t i = 0; i < count; i++) {
        const struct keylog_event *ev = keylog_ring_get_oldest_locked(i);

        /* Flush current burst row on a noticeable pause (>= 800 ms). */
        if (cur.len > 0U && ev->delta_ms >= 800U) {
            cur.avg_ms = (cur_ms_n > 0U) ? (uint16_t)(cur_ms_sum / cur_ms_n) : 0U;
            rows[row_head] = cur;
            row_head = (uint8_t)((row_head + 1U) % CADENCE_MAX_ROWS);
            if (row_count < CADENCE_MAX_ROWS) {
                row_count++;
            }
            memset(&cur, 0, sizeof(cur));
            cur_ms_sum = 0;
            cur_ms_n = 0;
        }

        cur.cps[cur.len++] = event_to_symbol_cp(ev);
        if (ev->delta_ms > 0U) {
            cur_ms_sum += ev->delta_ms;
            cur_ms_n++;
        }

        if (cur.len >= CADENCE_CHUNK_MAX || ev->kind == KEYLOG_TOK_ENTER) {
            cur.avg_ms = (cur_ms_n > 0U) ? (uint16_t)(cur_ms_sum / cur_ms_n) : 0U;
            rows[row_head] = cur;
            row_head = (uint8_t)((row_head + 1U) % CADENCE_MAX_ROWS);
            if (row_count < CADENCE_MAX_ROWS) {
                row_count++;
            }
            memset(&cur, 0, sizeof(cur));
            cur_ms_sum = 0;
            cur_ms_n = 0;
        }
    }

    if (cur.len > 0U) {
        cur.avg_ms = (cur_ms_n > 0U) ? (uint16_t)(cur_ms_sum / cur_ms_n) : 0U;
        rows[row_head] = cur;
        row_head = (uint8_t)((row_head + 1U) % CADENCE_MAX_ROWS);
        if (row_count < CADENCE_MAX_ROWS) {
            row_count++;
        }
    }

    uint8_t oldest = (uint8_t)((row_head + CADENCE_MAX_ROWS - row_count) % CADENCE_MAX_ROWS);
    for (uint8_t r = 0; r < row_count; r++) {
        const struct cadence_row *row = &rows[(oldest + r) % CADENCE_MAX_ROWS];
        int16_t ry = (int16_t)(3 + (int16_t)r * 9);

        /* Left speed bar (x = 2..32, max 30px): faster = wider, pause = tiny stub. */
        int16_t bar_w;
        if (row->avg_ms == 0U) {
            bar_w = 4;
        } else if (row->avg_ms <= 60U) {
            bar_w = 30;
        } else if (row->avg_ms >= 600U) {
            bar_w = 2;
        } else {
            bar_w = (int16_t)(30 - (((int32_t)(row->avg_ms - 60U) * 28) / 540));
            if (bar_w < 2) {
                bar_w = 2;
            }
        }
        keylog_canvas_fill_rect(2, (int16_t)(ry + 1), bar_w, 5, true);

        /* Right column: "<XXX>ms | <chunk>" */
        uint16_t disp_ms = (row->avg_ms > 999U) ? 999U : row->avg_ms;
        char prefix[12];
        snprintf(prefix, sizeof(prefix), "%3ums | ", (unsigned int)disp_ms);
        draw_str_6x8(38, ry, prefix, 1U, false);

        int16_t cx = (int16_t)(38 + 8 * 6);
        for (uint8_t k = 0; k < row->len; k++) {
            keylog_canvas_draw_glyph(&keylog_font_6x8, cx, ry, row->cps[k], 1U, false);
            cx = (int16_t)(cx + 6);
        }
    }
}
#endif /* SCREEN_ENABLE_CADENCE */

#ifdef SCREEN_ENABLE_RECEIPT
/* ---------------------------------------------------------------------------
 * Profile 15 — Typewriter Tape + Strikethrough ("RECEIPT")
 * ~22-column thermal receipt in 6x8; Backspace marks struck=true with 1px line.
 * --------------------------------------------------------------------------- */
static void render_receipt(uint16_t count) {
    keylog_canvas_draw_rect(0, 0, CANVAS_W, CANVAS_H, true);

    const uint16_t cols = 22U;
    const uint16_t max_rows = 18U;
    const int16_t margin_x = 6; /* (144 - 22*6) / 2 = 6px symmetric receipt margin */
    const int16_t margin_y = 3;
    const int16_t row_pitch = 9;

    /* Pass 1: count wrapped lines. */
    uint16_t col = 0;
    uint16_t line = 0;
    for (uint16_t i = 0; i < count; i++) {
        const struct keylog_event *ev = keylog_ring_get_oldest_locked(i);
        if (ev->kind == KEYLOG_TOK_CHAR || ev->kind == KEYLOG_TOK_SPACE) {
            if (col >= cols) {
                col = 0;
                line++;
            }
            col++;
        } else if (ev->kind == KEYLOG_TOK_TAB) {
            for (uint8_t s = 0; s < 2U; s++) {
                if (col >= cols) {
                    col = 0;
                    line++;
                }
                col++;
            }
        } else if (ev->kind == KEYLOG_TOK_ENTER) {
            col = 0;
            line++;
        }
    }
    if (col >= cols) {
        col = 0;
        line++;
    }

    uint16_t total_lines = (uint16_t)(line + 1U);
    uint16_t start_line = (total_lines > max_rows) ? (uint16_t)(total_lines - max_rows) : 0U;

    /* Pass 2: draw visible receipt lines + 1px strikethrough on struck chars. */
    col = 0;
    line = 0;
    for (uint16_t i = 0; i < count; i++) {
        const struct keylog_event *ev = keylog_ring_get_oldest_locked(i);
        if (ev->kind == KEYLOG_TOK_CHAR) {
            if (col >= cols) {
                col = 0;
                line++;
            }
            if (line >= start_line && (line - start_line) < max_rows) {
                int16_t gx = (int16_t)(margin_x + (int16_t)col * 6);
                int16_t gy = (int16_t)(margin_y + (int16_t)(line - start_line) * row_pitch);
                keylog_canvas_draw_glyph(&keylog_font_6x8, gx, gy, (uint8_t)ev->ch, 1U, false);
                if (ev->struck) {
                    keylog_canvas_draw_hline(gx, (int16_t)(gy + 3), 6, true);
                }
            }
            col++;
        } else if (ev->kind == KEYLOG_TOK_SPACE) {
            if (col >= cols) {
                col = 0;
                line++;
            }
            col++;
        } else if (ev->kind == KEYLOG_TOK_TAB) {
            for (uint8_t s = 0; s < 2U; s++) {
                if (col >= cols) {
                    col = 0;
                    line++;
                }
                col++;
            }
        } else if (ev->kind == KEYLOG_TOK_ENTER) {
            col = 0;
            line++;
        }
    }

    if (col >= cols) {
        col = 0;
        line++;
    }
    if (line >= start_line && (line - start_line) < max_rows) {
        int16_t gx = (int16_t)(margin_x + (int16_t)col * 6);
        int16_t gy = (int16_t)(margin_y + (int16_t)(line - start_line) * row_pitch);
        keylog_canvas_fill_rect(gx, gy, 6, 7, true);
    }
}
#endif /* SCREEN_ENABLE_RECEIPT */

#ifdef SCREEN_ENABLE_CRAWL
/* ---------------------------------------------------------------------------
 * Canvas Style 6 — Star Wars Opening Crawl ("CRAWL")
 * True 3D perspective plane projection: every scanline continuously tapers in
 * both X and Y toward a vanishing point above top-center, with uppercase bold
 * lettering, word-wrapping, sparse starfield, and Bayer horizon fade-out.
 * --------------------------------------------------------------------------- */
struct crawl_glyph_cache {
    const uint8_t *bmp;
    uint8_t box_w;
    uint8_t box_h;
    int8_t ofs_x;
    int8_t y_ofs;
};

static void crawl_push_line(struct crawl_line *lines, uint8_t *head, uint8_t *stored,
                            const struct crawl_line *src) {
    lines[*head] = *src;
    *head = (uint8_t)((*head + 1U) % CRAWL_MAX_LINES);
    if (*stored < CRAWL_MAX_LINES) {
        (*stored)++;
    }
}

static bool crawl_bayer_keep(int16_t x, int16_t y, uint8_t level) {
    /* 4x4 Bayer threshold matrix (0..15) for smooth 1-bit horizon fade-out. */
    static const uint8_t bayer4[4][4] = {
        {0, 8, 2, 10},
        {12, 4, 14, 6},
        {3, 11, 1, 9},
        {15, 7, 13, 5},
    };
    return level > bayer4[y & 3][x & 3];
}

static void render_crawl(uint16_t count) {
    struct crawl_line *lines = canvas_scratch.crawl.lines;
    char *text = canvas_scratch.crawl.text;

    /* Step 1: Build clean editable uppercase text stream (BSPC deletes, ENTER breaks). */
    uint16_t tlen = 0;
    uint16_t start = (count > CRAWL_TEXT_MAX) ? (uint16_t)(count - CRAWL_TEXT_MAX) : 0U;
    for (uint16_t i = start; i < count; i++) {
        const struct keylog_event *ev = keylog_ring_get_oldest_locked(i);
        if (ev->kind == KEYLOG_TOK_CHAR) {
            if (tlen < CRAWL_TEXT_MAX) {
                char c = ev->ch;
                if (c >= 'a' && c <= 'z') {
                    c = (char)(c - 'a' + 'A');
                }
                text[tlen++] = c;
            }
        } else if (ev->kind == KEYLOG_TOK_SPACE || ev->kind == KEYLOG_TOK_TAB) {
            if (tlen < CRAWL_TEXT_MAX) {
                text[tlen++] = ' ';
            }
        } else if (ev->kind == KEYLOG_TOK_ENTER) {
            if (tlen < CRAWL_TEXT_MAX) {
                text[tlen++] = '\n';
            }
        } else if (ev->kind == KEYLOG_TOK_BSPC) {
            if (tlen > 0U) {
                tlen--;
            }
        }
    }

    /* Step 2: Word-wrap into 16-column lines (preserves whole words like a movie crawl). */
    uint8_t head = 0;
    uint8_t stored = 0;
    struct crawl_line cur;
    cur.len = 0;

    uint16_t pos = 0;
    while (pos < tlen) {
        if (text[pos] == '\n') {
            crawl_push_line(lines, &head, &stored, &cur);
            cur.len = 0;
            pos++;
            continue;
        }

        if (text[pos] == ' ') {
            if (cur.len > 0U && cur.len < CRAWL_COLS) {
                cur.ch[cur.len++] = ' ';
            }
            pos++;
            continue;
        }

        /* Measure contiguous word length. */
        uint16_t wstart = pos;
        while (pos < tlen && text[pos] != ' ' && text[pos] != '\n') {
            pos++;
        }
        uint16_t wlen = (uint16_t)(pos - wstart);

        /* If word fits on a fresh line but not the remainder of current line, wrap first. */
        if (cur.len > 0U && wlen <= CRAWL_COLS && (uint16_t)(cur.len + wlen) > CRAWL_COLS) {
            while (cur.len > 0U && cur.ch[cur.len - 1U] == ' ') {
                cur.len--;
            }
            crawl_push_line(lines, &head, &stored, &cur);
            cur.len = 0;
        }

        /* Append word characters, hard-wrapping only if word itself exceeds CRAWL_COLS. */
        for (uint16_t k = 0; k < wlen; k++) {
            if (cur.len >= CRAWL_COLS) {
                crawl_push_line(lines, &head, &stored, &cur);
                cur.len = 0;
            }
            cur.ch[cur.len++] = text[wstart + k];
        }
    }

    /* Push active bottom line (age 0), even if empty so cursor appears at bottom-left. */
    crawl_push_line(lines, &head, &stored, &cur);

    /* Step 3: Draw sparse deterministic starfield across upper sky. */
    for (int16_t sy = 2; sy < 140; sy += 3) {
        uint32_t h = (uint32_t)sy * 2654435761U;
        if ((h & 3U) == 0U) {
            int16_t sx = (int16_t)((h >> 8) % (uint32_t)CANVAS_W);
            keylog_canvas_draw_pixel(sx, sy, true);
        }
    }

    /*
     * Step 4: True 3D perspective plane rasterizer.
     *
     * Tilted plane vanishing point sits at (x_c = 72, y_vp = -56).
     * For each screen scanline y in [6..165]:
     *   - dy     = y - y_vp  (ranges 62..221; linear in screen y)
     *   - scale  = dy / H_vp (ranges 0.28..1.00)
     *   - v(y)   = V_scale * (H_vp / dy - 1)   (virtual plane distance from bottom)
     *   - u(x,y) = (x - 72) * (U_half / (X_bot_half * scale))
     */
    const int32_t y_vp = -56;
    const int32_t y_bot = 165;
    const int32_t h_vp = y_bot - y_vp; /* 221 */
    const int32_t v_scale = 221;
    const int32_t v_line_pitch = 15;   /* 10 virtual px glyph + 5 virtual px line gap */
    const int32_t v_glyph_h = 10;
    const int32_t u_total_w = (int32_t)CRAWL_COLS * 8; /* 128 virtual px */
    const int32_t x_bot_half = 70;     /* 140px wide at bottom edge */
    const lv_font_t *font = &lv_font_unscii_8;

    int16_t cached_age = -1;
    struct crawl_glyph_cache gcache[CRAWL_COLS];
    uint8_t cached_len = 0;
    int32_t cached_u_start = 0;
    bool cached_has_cursor = false;

    for (int16_t y = 6; y <= y_bot; y++) {
        int32_t dy = (int32_t)y - y_vp;
        /* Virtual plane coordinate v >= 0 (increases upward into the distance). */
        int32_t v = (v_scale * (h_vp - dy)) / dy;
        int32_t age = v / v_line_pitch;
        int32_t v_in_line = v - age * v_line_pitch;

        if (age < 0 || age >= (int32_t)stored || v_in_line < 0 || v_in_line >= v_glyph_h) {
            continue;
        }

        /* Horizon fade-out in top 24px (y = 6..29) so receding lines dissolve into space. */
        uint8_t fade_lvl = 16U;
        if (y < 30) {
            fade_lvl = (uint8_t)(((y - 6) * 16) / 24);
            if (fade_lvl == 0U) {
                continue;
            }
        }

        /* Refresh per-line glyph cache only when scanline enters a new text row. */
        if ((int16_t)age != cached_age) {
            cached_age = (int16_t)age;
            uint8_t idx =
                (uint8_t)((head + CRAWL_MAX_LINES - 1U - (uint8_t)age) % CRAWL_MAX_LINES);
            const struct crawl_line *line = &lines[idx];
            cached_len = line->len;
            cached_has_cursor = (age == 0 && cached_len < CRAWL_COLS);

            /* Active line (age 0) stays left-aligned; committed lines center in the trapezoid. */
            if (age == 0) {
                cached_u_start = 0;
            } else {
                int32_t line_u_w = (int32_t)cached_len * 8;
                cached_u_start = (u_total_w - line_u_w) / 2;
            }

            for (uint8_t c = 0; c < cached_len; c++) {
                lv_font_glyph_dsc_t dsc;
                uint32_t cp = (uint8_t)line->ch[c];
                if (lv_font_get_glyph_dsc(font, &dsc, cp, 0) && dsc.box_w > 0U &&
                    dsc.box_h > 0U) {
                    gcache[c].bmp = lv_font_get_glyph_bitmap(font, cp);
                    gcache[c].box_w = (uint8_t)dsc.box_w;
                    gcache[c].box_h = (uint8_t)dsc.box_h;
                    gcache[c].ofs_x = (int8_t)dsc.ofs_x;
                    gcache[c].y_ofs = (int8_t)((int16_t)font->line_height -
                                               (int16_t)font->base_line - (int16_t)dsc.box_h -
                                               dsc.ofs_y);
                } else {
                    gcache[c].bmp = NULL;
                    gcache[c].box_w = 0;
                    gcache[c].box_h = 0;
                    gcache[c].ofs_x = 0;
                    gcache[c].y_ofs = 0;
                }
            }
        }

        if (cached_len == 0U && !cached_has_cursor) {
            continue;
        }

        /* Map v_in_line (0..v_glyph_h-1, bottom-up) to font row (0..7, top-down). */
        int16_t glyph_y = (int16_t)(((v_glyph_h - 1 - v_in_line) * 8) / v_glyph_h);

        /* Perspective half-width of the trapezoid at this scanline y. */
        int32_t half_w = (x_bot_half * dy) / h_vp;
        if (half_w <= 2) {
            continue;
        }
        int16_t x_left = (int16_t)(72 - half_w);
        int16_t x_right = (int16_t)(72 + half_w);
        if (x_left < 0) {
            x_left = 0;
        }
        if (x_right > CANVAS_W) {
            x_right = CANVAS_W;
        }

        /* Fixed-point (8 fractional bits) u stepping across [x_left..x_right). */
        int32_t span_x = (int32_t)(2 * half_w);
        int32_t du_fp = (u_total_w << 8) / span_x;
        int32_t u_fp = ((int32_t)(x_left - (72 - half_w)) * du_fp);

        for (int16_t x = x_left; x < x_right; x++, u_fp += du_fp) {
            int32_t u = (u_fp >> 8) - cached_u_start;
            if (u < 0) {
                continue;
            }
            int32_t col = u >> 3;
            int32_t gx = u & 7;

            bool lit = false;
            if (col < (int32_t)cached_len) {
                const struct crawl_glyph_cache *g = &gcache[col];
                if (g->bmp != NULL) {
                    int16_t bx = (int16_t)gx - (int16_t)g->ofs_x;
                    int16_t by = glyph_y - (int16_t)g->y_ofs;
                    if (bx >= 0 && bx < (int16_t)g->box_w && by >= 0 && by < (int16_t)g->box_h) {
                        uint32_t bit_idx = (uint32_t)by * (uint32_t)g->box_w + (uint32_t)bx;
                        lit = (g->bmp[bit_idx >> 3] & (uint8_t)(0x80U >> (bit_idx & 7U))) != 0U;
                    }
                }
            } else if (cached_has_cursor && col == (int32_t)cached_len && gx < 6) {
                lit = true;
            }

            if (lit && (fade_lvl >= 16U || crawl_bayer_keep(x, y, fade_lvl))) {
                keylog_canvas_draw_pixel(x, y, true);
            }
        }
    }
}
#endif /* SCREEN_ENABLE_CRAWL */

#ifdef SCREEN_ENABLE_DANCING_BABY
/* ---------------------------------------------------------------------------
 * Style 7: Dancing Baby + Keypress-Driven Stepped Lyrics ("Hacker Typer")
 * --------------------------------------------------------------------------- */

/*
 * ===========================================================================
 * EDITABLE LYRICS STRING
 * Paste your full lyric text inside the quotes below. Any newlines are
 * rendered as spaces, and the stream wraps seamlessly from end to start.
 * ===========================================================================
 */
static const char BABY_LYRICS_TEXT[] =
    "Ooga-chaka, ooga-ooga, ooga-chaka, ooga-ooga! "
    "I can't stop this feeling deep inside of me. "
    "Girl, you just don't realize what you do to me. "
    "When you hold me in your arms so tight, "
    "you let me know everything's all right. "
    "I'm hooked on a feeling! ";

struct baby_lyric_row {
    uint8_t x;
    uint8_t y;
    uint8_t max_chars;
};

/*
 * Explicit stepped row-width table around the 80x134 bottom-right dancing baby
 * sprite (anchored at x=62, y=32) using 6x8 monospace glyphs (line pitch 9px)
 * with a >= 3px visual gutter from the baby's union silhouette across all 162 frames.
 */
static const struct baby_lyric_row baby_lyric_rows[] = {
    { 4,   4, 22 },
    { 4,  13, 22 },
    { 4,  22, 22 },
    { 4,  31, 13 },
    { 4,  40, 11 },
    { 4,  49, 11 },
    { 4,  58, 11 },
    { 4,  67,  9 },
    { 4,  76,  9 },
    { 4,  85,  9 },
    { 4,  94,  9 },
    { 4, 103,  9 },
    { 4, 112,  9 },
    { 4, 121, 10 },
    { 4, 130, 12 },
    { 4, 139, 11 },
    { 4, 148, 11 },
    { 4, 157, 11 },
};

#define BABY_LYRIC_ROW_COUNT (sizeof(baby_lyric_rows) / sizeof(baby_lyric_rows[0]))
#define BABY_LYRIC_TOTAL_CAP 221U /* Sum of max_chars across all 18 rows */

static atomic_t baby_active = ATOMIC_INIT(0);
static atomic_t lyric_cursor_atomic = ATOMIC_INIT(0);
static size_t lyric_window_start = 0U;
static uint8_t baby_frame_idx = 0;

void keylog_canvas_baby_set_active(bool active) {
    atomic_set(&baby_active, active ? 1 : 0);
}

bool keylog_canvas_baby_on_keypress(void) {
    if (atomic_get(&baby_active) == 0) {
        return false;
    }
    atomic_inc(&lyric_cursor_atomic);
    return true;
}

void keylog_canvas_baby_advance_frame(void) {
    baby_frame_idx = (uint8_t)((baby_frame_idx + 1U) % DANCING_BABY_FRAME_COUNT);
}

static char baby_lyric_char_at(size_t idx, size_t lyric_len) {
    char ch = BABY_LYRICS_TEXT[idx % lyric_len];
    if (ch == '\r' || ch == '\n') {
        return ' ';
    }
    return ch;
}

static bool baby_is_break_punct(char ch) {
    return (ch == '-' || ch == ',' || ch == '.' || ch == '!' || ch == '?' || ch == ';' ||
            ch == ':');
}

/*
 * Word-wrap a single stepped row starting at `start` up to `limit_end`:
 * - Trims leading spaces so wrapped lines sit flush at x=4.
 * - Breaks at the last space (or breakable punctuation) that fits within max_chars.
 * - Hard-breaks mid-word only if a single word exceeds max_chars.
 */
static void baby_wrap_next_row(size_t start, size_t limit_end, size_t lyric_len, uint8_t max_chars,
                               size_t *out_draw_start, uint8_t *out_draw_len,
                               size_t *out_next_start) {
    while (start < limit_end && baby_lyric_char_at(start, lyric_len) == ' ') {
        start++;
    }

    *out_draw_start = start;
    size_t avail = limit_end - start;
    if (avail == 0U || max_chars == 0U) {
        *out_draw_len = 0U;
        *out_next_start = start;
        return;
    }

    if (avail <= (size_t)max_chars) {
        *out_draw_len = (uint8_t)avail;
        *out_next_start = start + avail;
        return;
    }

    /* Word ends cleanly right at max_chars. */
    if (baby_lyric_char_at(start + max_chars, lyric_len) == ' ') {
        *out_draw_len = max_chars;
        *out_next_start = start + max_chars + 1U;
        return;
    }

    /* Break at the last space that fits within max_chars. */
    for (uint8_t k = (uint8_t)(max_chars - 1U); k > 0U; k--) {
        if (baby_lyric_char_at(start + k, lyric_len) == ' ') {
            *out_draw_len = k;
            *out_next_start = start + k + 1U;
            return;
        }
    }

    /* Fallback: break after the last punctuation character that fits. */
    for (int16_t k = (int16_t)max_chars - 1; k >= 0; k--) {
        if (baby_is_break_punct(baby_lyric_char_at(start + (size_t)k, lyric_len))) {
            *out_draw_len = (uint8_t)(k + 1);
            *out_next_start = start + (size_t)k + 1U;
            return;
        }
    }

    /* Single word longer than max_chars: hard-break. */
    *out_draw_len = max_chars;
    *out_next_start = start + max_chars;
}

static void blit_dancing_baby_byte(size_t byte_idx, uint8_t val) {
    if (val == 0U) {
        return;
    }
    uint16_t sy = (uint16_t)(byte_idx / DANCING_BABY_STRIDE);
    uint16_t sx_base = (uint16_t)((byte_idx % DANCING_BABY_STRIDE) * 8U);
    int16_t dy = (int16_t)(DANCING_BABY_Y + (int16_t)sy);
    for (uint8_t bit = 0U; bit < 8U; bit++) {
        if ((val & (uint8_t)(0x80U >> bit)) != 0U) {
            uint16_t sx = (uint16_t)(sx_base + bit);
            if (sx < DANCING_BABY_W) {
                keylog_canvas_draw_pixel((int16_t)(DANCING_BABY_X + (int16_t)sx), dy, true);
            }
        }
    }
}

static void render_dancing_baby(void) {
    size_t lyric_len = sizeof(BABY_LYRICS_TEXT) - 1U;
    size_t lyric_cursor = (size_t)(uint32_t)atomic_get(&lyric_cursor_atomic);

    if (lyric_cursor < lyric_window_start) {
        lyric_window_start = 0U;
    }

    /* 1. Word-wrap stepped lyric rows; scroll upward by exact row-0 length when full. */
    if (lyric_len > 0U && lyric_cursor > 0U) {
        size_t row_starts[BABY_LYRIC_ROW_COUNT];
        uint8_t row_lens[BABY_LYRIC_ROW_COUNT];
        size_t active_rows = 0U;

        for (;;) {
            size_t pos = lyric_window_start;
            size_t row0_next = pos;
            active_rows = 0U;

            for (size_t r = 0U; r < BABY_LYRIC_ROW_COUNT; r++) {
                size_t draw_start = pos;
                uint8_t draw_len = 0U;
                size_t next_pos = pos;

                baby_wrap_next_row(pos, lyric_cursor, lyric_len, baby_lyric_rows[r].max_chars,
                                   &draw_start, &draw_len, &next_pos);
                row_starts[r] = draw_start;
                row_lens[r] = draw_len;
                active_rows = r + 1U;

                if (r == 0U) {
                    row0_next = next_pos;
                }
                pos = next_pos;
                if (pos >= lyric_cursor) {
                    break;
                }
            }

            if (pos >= lyric_cursor || row0_next <= lyric_window_start) {
                break;
            }
            lyric_window_start = row0_next;
        }

        for (size_t r = 0U; r < active_rows; r++) {
            const struct baby_lyric_row *row = &baby_lyric_rows[r];
            size_t start = row_starts[r];
            uint8_t len = row_lens[r];
            for (uint8_t c = 0U; c < len; c++) {
                char ch = baby_lyric_char_at(start + c, lyric_len);
                if (ch != ' ') {
                    keylog_canvas_draw_glyph(&keylog_font_6x8,
                                             (int16_t)(row->x + (int16_t)c * 6),
                                             (int16_t)row->y, (uint8_t)ch, 1U, false);
                }
            }
        }
    }

    /* 2. Stream-decode active PackBits RLE 1-bit baby frame directly into shared canvas (0 B RAM). */
    uint32_t rle_pos = dancing_baby_rle_offsets[baby_frame_idx];
    uint32_t rle_end = dancing_baby_rle_offsets[baby_frame_idx + 1U];
    size_t out_idx = 0U;

    while (rle_pos < rle_end && out_idx < DANCING_BABY_FRAME_BYTES) {
        uint8_t ctrl = dancing_baby_rle_data[rle_pos++];
        if (ctrl < 128U) {
            uint16_t count = (uint16_t)ctrl + 1U;
            for (uint16_t k = 0U;
                 k < count && rle_pos < rle_end && out_idx < DANCING_BABY_FRAME_BYTES; k++) {
                blit_dancing_baby_byte(out_idx++, dancing_baby_rle_data[rle_pos++]);
            }
        } else if (rle_pos < rle_end) {
            uint16_t count = (uint16_t)(257U - ctrl);
            uint8_t val = dancing_baby_rle_data[rle_pos++];
            if (val == 0U) {
                out_idx += count;
            } else {
                for (uint16_t k = 0U; k < count && out_idx < DANCING_BABY_FRAME_BYTES; k++) {
                    blit_dancing_baby_byte(out_idx++, val);
                }
            }
        }
    }
}
#endif /* SCREEN_ENABLE_DANCING_BABY */

#ifdef SCREEN_ENABLE_BRAWL
/* ---------------------------------------------------------------------------
 * Style 8: Homestar Runner vs. Strong Bad Keystroke-Actuated Brawl ("BRAWL")
 * --------------------------------------------------------------------------- */

static atomic_t brawl_active = ATOMIC_INIT(0);
static atomic_t brawl_press_seq = ATOMIC_INIT(0);
static atomic_t brawl_frame_atomic = ATOMIC_INIT(FRAME_IDLE);

void keylog_canvas_brawl_set_active(bool active) {
    if (active) {
        atomic_set(&brawl_press_seq, 0);
        atomic_set(&brawl_frame_atomic, FRAME_IDLE);
        atomic_set(&brawl_active, 1);
    } else {
        atomic_set(&brawl_active, 0);
        atomic_set(&brawl_frame_atomic, FRAME_IDLE);
    }
}

bool keylog_canvas_brawl_on_keypress(void) {
    if (atomic_get(&brawl_active) == 0) {
        return false;
    }
    /*
     * Odd keypresses (1st, 3rd, 5th...): Homestar punches Strong Bad (HS_PUNCH_1 / HS_PUNCH_2).
     * Even keypresses (2nd, 4th, 6th...): Strong Bad punches Homestar (SB_PUNCH_1 / SB_PUNCH_2).
     */
    static const uint8_t punch_cycle[4] = {
        FRAME_HS_PUNCH_1,
        FRAME_SB_PUNCH_1,
        FRAME_HS_PUNCH_2,
        FRAME_SB_PUNCH_2,
    };
    uint32_t seq = (uint32_t)atomic_inc(&brawl_press_seq);
    atomic_set(&brawl_frame_atomic, (atomic_val_t)punch_cycle[seq & 3U]);
    return true;
}

void keylog_canvas_brawl_reset_idle(void) {
    atomic_set(&brawl_frame_atomic, FRAME_IDLE);
}

bool keylog_canvas_brawl_is_idle(void) {
    return (uint8_t)atomic_get(&brawl_frame_atomic) == FRAME_IDLE;
}

static void render_brawl(lv_obj_t *canvas, bool dark_mode) {
    lv_color_t bg = dark_mode ? lv_color_black() : lv_color_white();
    lv_color_t fg = dark_mode ? lv_color_white() : lv_color_black();
    lv_canvas_set_palette(canvas, 0, bg);
    lv_canvas_set_palette(canvas, 1, fg);

    uint8_t frame_idx = (uint8_t)atomic_get(&brawl_frame_atomic);
    if (frame_idx >= BRAWL_FRAME_COUNT) {
        frame_idx = FRAME_IDLE;
    }
    memcpy(&keylog_canvas_buf[CANVAS_PALETTE_BYTES], brawl_frames[frame_idx], BRAWL_FRAME_BYTES);
}
#endif /* SCREEN_ENABLE_BRAWL */

#ifdef SCREEN_HAS_PORTRAIT
/* ---------------------------------------------------------------------------
 * Custom Portrait Status Screen ("PORTRAIT"):
 *   - Full-screen 144x168 1-bit Atkinson dithered portrait
 *   - Top-left vertical layer stack (3x5 inactive / 5x10 active)
 *   - 5-node sparkle Bluetooth halo arc over the wig
 *   - Split battery readouts (5x10 digits) with tight 1px white digit halo
 * --------------------------------------------------------------------------- */

#define PORTRAIT_LAYER_COUNT 5U

static const char *const portrait_layer_names[PORTRAIT_LAYER_COUNT] = {
    "MAIN", "LOWER", "RAISE", "ADJUST", "MOUSE",
};

/* Compact 3x5 uppercase glyph rows (bits 2..0 = left..right) for inactive layers. */
struct glyph_3x5 {
    char ch;
    uint8_t rows[5];
};

static const struct glyph_3x5 portrait_font_3x5[] = {
    { 'A', { 0x2, 0x5, 0x7, 0x5, 0x5 } },
    { 'D', { 0x6, 0x5, 0x5, 0x5, 0x6 } },
    { 'E', { 0x7, 0x4, 0x6, 0x4, 0x7 } },
    { 'I', { 0x7, 0x2, 0x2, 0x2, 0x7 } },
    { 'J', { 0x1, 0x1, 0x1, 0x5, 0x2 } },
    { 'L', { 0x4, 0x4, 0x4, 0x4, 0x7 } },
    { 'M', { 0x5, 0x7, 0x5, 0x5, 0x5 } },
    { 'N', { 0x5, 0x7, 0x7, 0x5, 0x5 } },
    { 'O', { 0x7, 0x5, 0x5, 0x5, 0x7 } },
    { 'R', { 0x6, 0x5, 0x6, 0x5, 0x5 } },
    { 'S', { 0x3, 0x4, 0x2, 0x1, 0x6 } },
    { 'T', { 0x7, 0x2, 0x2, 0x2, 0x2 } },
    { 'U', { 0x5, 0x5, 0x5, 0x5, 0x7 } },
    { 'W', { 0x5, 0x5, 0x7, 0x7, 0x5 } },
};

/* Crisp 5x10 uppercase + digit glyph rows (bits 4..0) for active layer & battery. */
struct glyph_5x10 {
    char ch;
    uint8_t rows[10];
};

static const struct glyph_5x10 portrait_font_5x10[] = {
    { '0', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { '2', { 0x0E, 0x11, 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10, 0x1F } },
    { '3', { 0x0E, 0x11, 0x01, 0x01, 0x06, 0x01, 0x01, 0x01, 0x11, 0x0E } },
    { '4', { 0x02, 0x06, 0x06, 0x0A, 0x12, 0x1F, 0x1F, 0x02, 0x02, 0x02 } },
    { '5', { 0x1F, 0x10, 0x10, 0x10, 0x1E, 0x01, 0x01, 0x01, 0x11, 0x0E } },
    { '6', { 0x0E, 0x11, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { '7', { 0x1F, 0x01, 0x01, 0x02, 0x02, 0x04, 0x04, 0x08, 0x08, 0x08 } },
    { '8', { 0x0E, 0x11, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { '9', { 0x0E, 0x11, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x02, 0x02, 0x0C } },
    { '-', { 0x00, 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00, 0x00, 0x00 } },
    { 'A', { 0x0E, 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11, 0x11, 0x11 } },
    { 'D', { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E } },
    { 'E', { 0x1F, 0x10, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10, 0x10, 0x1F } },
    { 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C } },
    { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
    { 'M', { 0x11, 0x1B, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11, 0x11, 0x11 } },
    { 'N', { 0x11, 0x19, 0x19, 0x15, 0x15, 0x13, 0x13, 0x11, 0x11, 0x11 } },
    { 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'R', { 0x1E, 0x11, 0x11, 0x11, 0x1E, 0x14, 0x14, 0x12, 0x12, 0x11 } },
    { 'S', { 0x0E, 0x11, 0x11, 0x10, 0x0E, 0x01, 0x01, 0x11, 0x11, 0x0E } },
    { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
    { 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'W', { 0x11, 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x1B, 0x1B, 0x11 } },
};

static void draw_portrait_text_3x5(int16_t x0, int16_t y0, const char *text) {
    int16_t x = x0;
    for (size_t i = 0U; text[i] != '\0'; i++) {
        char c = text[i];
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - ('a' - 'A'));
        }
        const struct glyph_3x5 *g = NULL;
        for (size_t k = 0U; k < ARRAY_SIZE(portrait_font_3x5); k++) {
            if (portrait_font_3x5[k].ch == c) {
                g = &portrait_font_3x5[k];
                break;
            }
        }
        if (g != NULL) {
            for (int16_t r = 0; r < 5; r++) {
                uint8_t bits = g->rows[r];
                for (int16_t col = 0; col < 3; col++) {
                    if ((bits & (0x4U >> col)) != 0U) {
                        keylog_canvas_draw_pixel((int16_t)(x + col), (int16_t)(y0 + r), true);
                    }
                }
            }
        }
        x = (int16_t)(x + 4);
    }
}

static void draw_portrait_text_5x10(int16_t x0, int16_t y0, const char *text, bool halo) {
    if (halo) {
        /* Tight 1px white halo hugging only the lit digit pixels (preserves chest contours). */
        int16_t hx = x0;
        for (size_t i = 0U; text[i] != '\0'; i++) {
            char c = text[i];
            if (c >= 'a' && c <= 'z') {
                c = (char)(c - ('a' - 'A'));
            }
            const struct glyph_5x10 *g = NULL;
            for (size_t k = 0U; k < ARRAY_SIZE(portrait_font_5x10); k++) {
                if (portrait_font_5x10[k].ch == c) {
                    g = &portrait_font_5x10[k];
                    break;
                }
            }
            if (g != NULL) {
                for (int16_t r = 0; r < 10; r++) {
                    uint8_t bits = g->rows[r];
                    for (int16_t col = 0; col < 5; col++) {
                        if ((bits & (0x10U >> col)) != 0U) {
                            int16_t px = (int16_t)(hx + col);
                            int16_t py = (int16_t)(y0 + r);
                            for (int16_t dy = -1; dy <= 1; dy++) {
                                for (int16_t dx = -1; dx <= 1; dx++) {
                                    keylog_canvas_draw_pixel((int16_t)(px + dx),
                                                             (int16_t)(py + dy), false);
                                }
                            }
                        }
                    }
                }
            }
            hx = (int16_t)(hx + 6);
        }
    }

    int16_t x = x0;
    for (size_t i = 0U; text[i] != '\0'; i++) {
        char c = text[i];
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - ('a' - 'A'));
        }
        const struct glyph_5x10 *g = NULL;
        for (size_t k = 0U; k < ARRAY_SIZE(portrait_font_5x10); k++) {
            if (portrait_font_5x10[k].ch == c) {
                g = &portrait_font_5x10[k];
                break;
            }
        }
        if (g != NULL) {
            for (int16_t r = 0; r < 10; r++) {
                uint8_t bits = g->rows[r];
                for (int16_t col = 0; col < 5; col++) {
                    if ((bits & (0x10U >> col)) != 0U) {
                        keylog_canvas_draw_pixel((int16_t)(x + col), (int16_t)(y0 + r), true);
                    }
                }
            }
        }
        x = (int16_t)(x + 6);
    }
}

static void draw_portrait_layers(uint8_t active_layer) {
    int16_t y = 5;
    uint8_t clamped = (active_layer < PORTRAIT_LAYER_COUNT) ? active_layer : 0U;

    for (uint8_t i = 0U; i < PORTRAIT_LAYER_COUNT; i++) {
        if (i == clamped) {
            y = (int16_t)(y + 1);
            draw_portrait_text_5x10(3, y, portrait_layer_names[i], false);
            y = (int16_t)(y + 12);
        } else {
            draw_portrait_text_3x5(4, y, portrait_layer_names[i]);
            y = (int16_t)(y + 7);
        }
    }
}

static void draw_portrait_bt_sparkle(int16_t cx, int16_t cy, bool is_active, bool is_connected) {
    if (is_active) {
        /* Active BT profile (0..4): always render the full flared starburst. */
        for (int16_t dy = -9; dy <= 9; dy++) {
            keylog_canvas_draw_pixel(cx, (int16_t)(cy + dy), true);
        }
        for (int16_t dx = -7; dx <= 7; dx++) {
            keylog_canvas_draw_pixel((int16_t)(cx + dx), cy, true);
        }
        /* Inner halo ring + diagonal flare ticks. */
        static const int8_t flare_pts[][2] = {
            { -1, -4 }, {  1, -4 }, { -1,  4 }, {  1,  4 },
            { -4, -4 }, {  4, -4 }, { -4,  4 }, {  4,  4 },
            { -3, -3 }, { -2, -3 }, {  2, -3 }, {  3, -3 },
            { -3,  3 }, { -2,  3 }, {  2,  3 }, {  3,  3 },
            { -3, -2 }, {  3, -2 }, { -3,  2 }, {  3,  2 },
            { -4, -1 }, {  4, -1 }, { -4,  1 }, {  4,  1 },
        };
        for (size_t i = 0U; i < ARRAY_SIZE(flare_pts); i++) {
            keylog_canvas_draw_pixel((int16_t)(cx + flare_pts[i][0]),
                                     (int16_t)(cy + flare_pts[i][1]), true);
        }
        if (is_connected) {
            /* Connected: solid filled core. */
            keylog_canvas_draw_pixel((int16_t)(cx - 1), (int16_t)(cy - 1), true);
            keylog_canvas_draw_pixel((int16_t)(cx + 1), (int16_t)(cy - 1), true);
            keylog_canvas_draw_pixel((int16_t)(cx - 1), (int16_t)(cy + 1), true);
            keylog_canvas_draw_pixel((int16_t)(cx + 1), (int16_t)(cy + 1), true);
        } else {
            /* Advertising/unconnected: hollow core with identical full outer flare. */
            keylog_canvas_draw_pixel(cx, cy, false);
        }
        /* Subtle 1px inner gap around center cross for glint contrast. */
        keylog_canvas_draw_pixel((int16_t)(cx - 2), (int16_t)(cy - 2), false);
        keylog_canvas_draw_pixel((int16_t)(cx + 2), (int16_t)(cy - 2), false);
        keylog_canvas_draw_pixel((int16_t)(cx - 2), (int16_t)(cy + 2), false);
        keylog_canvas_draw_pixel((int16_t)(cx + 2), (int16_t)(cy + 2), false);
    } else {
        /* Inactive profile: 4-point hollow diamond sparkle with cardinal tips at +/-5px. */
        keylog_canvas_draw_pixel(cx, (int16_t)(cy - 5), true);
        keylog_canvas_draw_pixel(cx, (int16_t)(cy + 5), true);
        keylog_canvas_draw_pixel((int16_t)(cx - 5), cy, true);
        keylog_canvas_draw_pixel((int16_t)(cx + 5), cy, true);
        static const int8_t diamond_pts[][2] = {
            { -1, -3 }, {  1, -3 }, { -2, -2 }, {  2, -2 },
            { -3, -1 }, {  3, -1 }, { -3,  1 }, {  3,  1 },
            { -2,  2 }, {  2,  2 }, { -1,  3 }, {  1,  3 },
        };
        for (size_t i = 0U; i < ARRAY_SIZE(diamond_pts); i++) {
            keylog_canvas_draw_pixel((int16_t)(cx + diamond_pts[i][0]),
                                     (int16_t)(cy + diamond_pts[i][1]), true);
        }
    }
}

static void draw_portrait_battery_text(int16_t cx, int16_t cy, const char *text) {
    size_t len = strlen(text);
    if (len == 0U) {
        return;
    }

    int16_t text_w = (int16_t)(len * 6U - 1U);
    int16_t x0 = (int16_t)(cx - text_w / 2);
    int16_t y0 = (int16_t)(cy - 5);
    draw_portrait_text_5x10(x0, y0, text, true);
}

void keylog_canvas_render_portrait(lv_obj_t *canvas, const struct status_state *state,
                                   bool dark_mode) {
    if (canvas == NULL || state == NULL) {
        return;
    }

    lv_color_t bg = dark_mode ? lv_color_black() : lv_color_white();
    lv_color_t fg = dark_mode ? lv_color_white() : lv_color_black();
    lv_canvas_set_palette(canvas, 0, bg);
    lv_canvas_set_palette(canvas, 1, fg);

    /* 1. Base 144x168 1-bit portrait layer. */
    memcpy(&keylog_canvas_buf[CANVAS_PALETTE_BYTES], portrait_status_bitmap, PORTRAIT_BYTES);

    /* 2. Top-left vertical layer indicator stack (active layer enlarged). */
    draw_portrait_layers(state->layer_index);

    /* 3. Bluetooth connection halo (5 sparkles over the wig). */
    for (uint8_t i = 0U; i < BT_ARC_COUNT; i++) {
#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
        bool is_active = ((int)i == state->active_profile_index);
        bool is_connected = is_active && state->active_profile_connected;
#else
        bool is_active = false;
        bool is_connected = false;
#endif
        draw_portrait_bt_sparkle(portrait_bt_nodes[i].x, portrait_bt_nodes[i].y,
                                 is_active, is_connected);
    }

    /* 4. Split battery readouts with tight 1px white halo around digits. */
    char left_buf[8];
    uint8_t left_lvl = (state->battery > 100U) ? 100U : state->battery;
    snprintf(left_buf, sizeof(left_buf), "%u", (unsigned int)left_lvl);
    draw_portrait_battery_text(LEFT_BATT_X, LEFT_BATT_Y, left_buf);

    char right_buf[8];
    if (state->battery_p == 0U) {
        snprintf(right_buf, sizeof(right_buf), "--");
    } else {
        uint8_t right_lvl = (state->battery_p > 100U) ? 100U : state->battery_p;
        snprintf(right_buf, sizeof(right_buf), "%u", (unsigned int)right_lvl);
    }
    draw_portrait_battery_text(RIGHT_BATT_X, RIGHT_BATT_Y, right_buf);

    lv_obj_invalidate(canvas);
}
#endif /* SCREEN_HAS_PORTRAIT */

/* ---------------------------------------------------------------------------
 * Public canvas lifecycle & dispatch
 * --------------------------------------------------------------------------- */

lv_obj_t *keylog_canvas_create(lv_obj_t *parent) {
    lv_obj_t *canvas = lv_canvas_create(parent);
    lv_obj_align(canvas, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_canvas_set_buffer(canvas, keylog_canvas_buf, CANVAS_W, CANVAS_H, LV_IMG_CF_INDEXED_1BIT);
    keylog_canvas_clear(canvas, false);
    lv_obj_add_flag(canvas, LV_OBJ_FLAG_HIDDEN);
    return canvas;
}

#ifdef SCREEN_HAS_KEYLOG_CANVAS
void keylog_canvas_render(lv_obj_t *canvas, enum keylog_style_id style, bool dark_mode) {
    if (canvas == NULL) {
        return;
    }

#ifdef SCREEN_ENABLE_BRAWL
    if (style == KEYLOG_STYLE_BRAWL) {
        render_brawl(canvas, dark_mode);
        lv_obj_invalidate(canvas);
        return;
    }
#endif

#if defined(SCREEN_HAS_RING_CANVAS) || defined(SCREEN_ENABLE_DANCING_BABY)
    /*
     * Dancing Baby is locked to PHYSICAL Dark Mode on Sharp MIP (sharp,ls0xx):
     * under LV_COLOR_DEPTH_1, lv_color_white() renders as physical black and
     * lv_color_black() renders as physical white/silver, so passing dark_mode=false
     * sets palette[0]=physical black bg and palette[1]=physical white baby/lyrics.
     */
#ifdef SCREEN_ENABLE_DANCING_BABY
    bool effective_dark = (style == KEYLOG_STYLE_DANCING_BABY) ? false : dark_mode;
#else
    bool effective_dark = dark_mode;
#endif
    keylog_canvas_clear(canvas, effective_dark);

    keylog_ring_lock();
#ifdef SCREEN_HAS_RING_CANVAS
    uint16_t count = keylog_ring_count_locked();
#endif

    switch (style) {
#ifdef SCREEN_ENABLE_BADGES
    case KEYLOG_STYLE_BADGES:
        render_badges(count);
        break;
#endif
#ifdef SCREEN_ENABLE_RECEDE
    case KEYLOG_STYLE_RECEDE:
        render_recede(count);
        break;
#endif
#ifdef SCREEN_ENABLE_CAD_HERO
    case KEYLOG_STYLE_CAD_HERO:
        render_cad_hero(count);
        break;
#endif
#ifdef SCREEN_ENABLE_CADENCE
    case KEYLOG_STYLE_CADENCE:
        render_cadence(count);
        break;
#endif
#ifdef SCREEN_ENABLE_RECEIPT
    case KEYLOG_STYLE_RECEIPT:
        render_receipt(count);
        break;
#endif
#ifdef SCREEN_ENABLE_CRAWL
    case KEYLOG_STYLE_CRAWL:
        render_crawl(count);
        break;
#endif
#ifdef SCREEN_ENABLE_DANCING_BABY
    case KEYLOG_STYLE_DANCING_BABY:
        render_dancing_baby();
        break;
#endif
    default:
        break;
    }

    keylog_ring_unlock();
    lv_obj_invalidate(canvas);
#else
    ARG_UNUSED(style);
    ARG_UNUSED(dark_mode);
#endif
}
#endif /* SCREEN_HAS_KEYLOG_CANVAS */

#endif /* SCREEN_HAS_SHARED_CANVAS */
