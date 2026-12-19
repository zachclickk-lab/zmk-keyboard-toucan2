/*
 * Shared 1-bit LVGL v8 canvas renderer and 6 experimental live-typing styles
 * for Toucan 2's 144x168 Sharp MIP central display.
 *
 * Uses a single static 1-bit indexed buffer (~3 KB RAM) reused across all 6
 * styles, strictly event-driven on key-down or profile switch (zero timers).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../assets/keylog_fonts.h"
#include "keylog_canvas.h"
#include "util.h"

#define CANVAS_W             SCREEN_WIDTH
#define CANVAS_H             SCREEN_HEIGHT
#define CANVAS_STRIDE        ((CANVAS_W + 7U) / 8U) /* 18 bytes/row */
#define CANVAS_PALETTE_BYTES (2U * sizeof(lv_color32_t))

/* Single static 1-bit buffer shared by all 6 experimental canvas profiles (~3,032 B). */
static LV_ATTRIBUTE_MEM_ALIGN uint8_t
    keylog_canvas_buf[LV_CANVAS_BUF_SIZE_INDEXED_1BIT(CANVAS_W, CANVAS_H)];

/* ---------------------------------------------------------------------------
 * Compact 3x5 (in 4x6 cell) 1-bit bitmap table strictly for Profile 12 top band.
 * 72 glyphs x 2 bytes = 144 bytes Flash. Lowercase a-z folds to uppercase A-Z.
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

static void draw_str_6x8(int16_t x, int16_t y, const char *s, uint8_t scale, bool inverted) {
    int16_t cx = x;
    int16_t step = (int16_t)(6 * scale);
    while (*s != '\0') {
        keylog_canvas_draw_glyph(&keylog_font_6x8, cx, y, (uint8_t)(*s), scale, inverted);
        cx = (int16_t)(cx + step);
        s++;
    }
}

static void draw_dotted_hline(int16_t x, int16_t y, int16_t w) {
    for (int16_t cx = x; cx < x + w; cx += 2) {
        keylog_canvas_draw_pixel(cx, y, true);
    }
}

/* ---------------------------------------------------------------------------
 * Token formatting helpers shared across the 6 styles
 * --------------------------------------------------------------------------- */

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

static char event_to_ascii_char(const struct keylog_event *ev) {
    if (ev->kind == KEYLOG_TOK_CHAR) {
        return ev->ch;
    }
    switch (ev->kind) {
    case KEYLOG_TOK_SPACE:
        return '.';
    case KEYLOG_TOK_ENTER:
        return '/';
    case KEYLOG_TOK_BSPC:
        return '<';
    case KEYLOG_TOK_TAB:
        return '>';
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

/* ---------------------------------------------------------------------------
 * Profile 11 — Inverted Inline Token Badges ("BADGES")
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

/* ---------------------------------------------------------------------------
 * Profile 12 — Perspective Receding History ("RECEDE")
 * Top band (~62px): 4x6 micro-text (35x10 = 350 cells)
 * Mid band (~62px): 6x8 medium text (23x7 = 161 cells)
 * Bot band (~44px): 6x12 large text (23x3 = 69 cells)
 * --------------------------------------------------------------------------- */
static void render_recede(uint16_t count) {
    keylog_canvas_draw_rect(0, 0, CANVAS_W, CANVAS_H, true);
    draw_dotted_hline(2, 62, CANVAS_W - 4);
    draw_dotted_hline(2, 124, CANVAS_W - 4);

    const uint16_t bot_cols = 23U, bot_rows = 3U, bot_cells = 69U;
    const uint16_t mid_cols = 23U, mid_cells = 161U;
    const uint16_t top_cols = 35U, top_cells = 350U;
    const uint16_t total_cap = (uint16_t)(bot_cells + mid_cells + top_cells);

    uint16_t limit = (count < total_cap) ? count : total_cap;
    for (uint16_t rev = 0; rev < limit; rev++) {
        const struct keylog_event *ev = keylog_ring_get_newest_locked(rev);
        uint16_t cp = event_to_symbol_cp(ev);

        if (rev < bot_cells) {
            uint16_t pos = (uint16_t)(bot_cells - 1U - rev);
            uint16_t r = pos / bot_cols;
            uint16_t c = pos % bot_cols;
            int16_t gx = (int16_t)(3 + (int16_t)c * 6);
            int16_t gy = (int16_t)(128 + (int16_t)r * 12);
            if (rev == 0U) {
                keylog_canvas_fill_rect(gx, gy, 6, 12, true);
                keylog_canvas_draw_glyph(&keylog_font_6x12, gx, gy, cp, 1U, true);
            } else {
                keylog_canvas_draw_glyph(&keylog_font_6x12, gx, gy, cp, 1U, false);
            }
        } else if (rev < (uint16_t)(bot_cells + mid_cells)) {
            uint16_t mrev = (uint16_t)(rev - bot_cells);
            uint16_t pos = (uint16_t)(mid_cells - 1U - mrev);
            uint16_t r = pos / mid_cols;
            uint16_t c = pos % mid_cols;
            int16_t gx = (int16_t)(3 + (int16_t)c * 6);
            int16_t gy = (int16_t)(65 + (int16_t)r * 8);
            keylog_canvas_draw_glyph(&keylog_font_6x8, gx, gy, cp, 1U, false);
        } else {
            uint16_t trev = (uint16_t)(rev - bot_cells - mid_cells);
            uint16_t pos = (uint16_t)(top_cells - 1U - trev);
            uint16_t r = pos / top_cols;
            uint16_t c = pos % top_cols;
            int16_t gx = (int16_t)(2 + (int16_t)c * 4);
            int16_t gy = (int16_t)(2 + (int16_t)r * 6);
            draw_glyph_4x6(gx, gy, cp, false);
        }
    }

    /* Empty-state cursor indicator at bottom-right cell of bottom band. */
    if (count == 0U) {
        int16_t gx = (int16_t)(3 + (int16_t)(bot_cols - 1U) * 6);
        int16_t gy = (int16_t)(128 + (int16_t)(bot_rows - 1U) * 12);
        keylog_canvas_fill_rect(gx, gy, 6, 12, true);
    }
}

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

/* ---------------------------------------------------------------------------
 * Profile 14 — Cadence / Rhythm Ticker ("CADENCE")
 * Vertical divider at x = 34; left speed bar (0..32px), right "<XXX>ms | <chunk>"
 * --------------------------------------------------------------------------- */
#define CADENCE_MAX_ROWS  18U
#define CADENCE_CHUNK_MAX 9U
#define RAIN_COLS         18U
#define RAIN_ROWS         21U

struct cadence_row {
    uint16_t avg_ms;
    uint8_t len;
    uint16_t cps[CADENCE_CHUNK_MAX];
};

/* Shared scratch buffer (keeps display workqueue stack usage flat). */
static union {
    struct cadence_row cadence_rows[CADENCE_MAX_ROWS];
    char rain_grid[RAIN_COLS][RAIN_ROWS];
} canvas_scratch;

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

/* ---------------------------------------------------------------------------
 * Profile 16 — Step-Driven Vertical Cascade ("RAIN")
 * 18x21 grid of 8x8 cells (lv_font_unscii_8); advances 1 cell downward per key,
 * wraps right-to-left (or starts a new column on Space/Enter), inverted lead block.
 * --------------------------------------------------------------------------- */
static void render_rain(uint16_t count) {
    char (*grid)[RAIN_ROWS] = canvas_scratch.rain_grid;
    memset(canvas_scratch.rain_grid, 0, sizeof(canvas_scratch.rain_grid));

    uint8_t col = RAIN_COLS - 1U;
    uint8_t row = 0U;
    bool has_lead = false;
    uint8_t lead_col = col;
    uint8_t lead_row = 0U;

    for (uint16_t i = 0; i < count; i++) {
        const struct keylog_event *ev = keylog_ring_get_oldest_locked(i);
        if (ev->kind == KEYLOG_TOK_SPACE || ev->kind == KEYLOG_TOK_ENTER) {
            if (row > 0U) {
                col = (col == 0U) ? (RAIN_COLS - 1U) : (uint8_t)(col - 1U);
                row = 0U;
                memset(grid[col], 0, RAIN_ROWS);
            }
            continue;
        }

        grid[col][row] = event_to_ascii_char(ev);
        lead_col = col;
        lead_row = row;
        has_lead = true;

        row++;
        if (row >= RAIN_ROWS) {
            col = (col == 0U) ? (RAIN_COLS - 1U) : (uint8_t)(col - 1U);
            row = 0U;
            memset(grid[col], 0, RAIN_ROWS);
        }
    }

    for (uint8_t c = 0; c < RAIN_COLS; c++) {
        for (uint8_t r = 0; r < RAIN_ROWS; r++) {
            char ch = grid[c][r];
            if (ch == '\0') {
                continue;
            }
            int16_t gx = (int16_t)((int16_t)c * 8);
            int16_t gy = (int16_t)((int16_t)r * 8);
            if (has_lead && c == lead_col && r == lead_row) {
                keylog_canvas_fill_rect(gx, gy, 8, 8, true);
                keylog_canvas_draw_glyph(&lv_font_unscii_8, gx, gy, (uint8_t)ch, 1U, true);
            } else {
                keylog_canvas_draw_glyph(&lv_font_unscii_8, gx, gy, (uint8_t)ch, 1U, false);
            }
        }
    }

    if (!has_lead) {
        keylog_canvas_fill_rect((int16_t)((RAIN_COLS - 1U) * 8U), 0, 8, 8, true);
    }
}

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

void keylog_canvas_render(lv_obj_t *canvas, enum keylog_style_id style, bool dark_mode) {
    if (canvas == NULL) {
        return;
    }

    keylog_canvas_clear(canvas, dark_mode);

    keylog_ring_lock();
    uint16_t count = keylog_ring_count_locked();

    switch (style) {
    case KEYLOG_STYLE_CANVAS_BADGES:
        render_badges(count);
        break;
    case KEYLOG_STYLE_CANVAS_RECEDE:
        render_recede(count);
        break;
    case KEYLOG_STYLE_CANVAS_CAD_HERO:
        render_cad_hero(count);
        break;
    case KEYLOG_STYLE_CANVAS_CADENCE:
        render_cadence(count);
        break;
    case KEYLOG_STYLE_CANVAS_RECEIPT:
        render_receipt(count);
        break;
    case KEYLOG_STYLE_CANVAS_RAIN:
        render_rain(count);
        break;
    default:
        break;
    }

    keylog_ring_unlock();
    lv_obj_invalidate(canvas);
}
