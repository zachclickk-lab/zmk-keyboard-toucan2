#pragma once

#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>

#include "screen_manifest_gen.h"
#ifdef SCREEN_HAS_KEYLOG
#include "keylog.h"
#endif
#include "util.h"

#ifdef SCREEN_HAS_SHARED_CANVAS
/* Shared 1-bit canvas drawing primitives (all driven by a single dark_mode polarity flag). */
void keylog_canvas_clear(lv_obj_t *canvas, bool dark_mode);
void keylog_canvas_draw_pixel(int16_t x, int16_t y, bool on);
void keylog_canvas_draw_hline(int16_t x, int16_t y, int16_t w, bool on);
void keylog_canvas_draw_vline(int16_t x, int16_t y, int16_t h, bool on);
void keylog_canvas_draw_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on);
void keylog_canvas_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, bool on);
void keylog_canvas_draw_glyph(const lv_font_t *font, int16_t x, int16_t y, uint32_t cp,
                              uint8_t scale, bool inverted);
void keylog_canvas_save_rows_1bit(uint8_t *dst, int16_t y_start, int16_t row_count);
void keylog_canvas_restore_rows_1bit(const uint8_t *src, int16_t y_start, int16_t row_count);

/* Create the shared 144x168 1-bit LVGL canvas inside parent (hidden by default). */
lv_obj_t *keylog_canvas_create(lv_obj_t *parent);
#endif /* SCREEN_HAS_SHARED_CANVAS */

#ifdef SCREEN_HAS_KEYLOG_CANVAS
/* Render one of the live-typing canvas styles from the shared ring buffer. */
void keylog_canvas_render(lv_obj_t *canvas, enum keylog_style_id style, bool dark_mode);
#endif /* SCREEN_HAS_KEYLOG_CANVAS */

#ifdef SCREEN_ENABLE_DANCING_BABY
/* Dancing Baby + Hacker-Typer stepped lyrics state controls. */
void keylog_canvas_baby_set_active(bool active);
bool keylog_canvas_baby_on_keypress(void);
void keylog_canvas_baby_advance_frame(void);
#endif /* SCREEN_ENABLE_DANCING_BABY */

#ifdef SCREEN_ENABLE_BRAWL
/* Homestar vs. Strong Bad keystroke-actuated BRAWL state controls. */
void keylog_canvas_brawl_set_active(bool active);
bool keylog_canvas_brawl_on_keypress(void);
void keylog_canvas_brawl_reset_idle(void);
bool keylog_canvas_brawl_is_idle(void);
#endif /* SCREEN_ENABLE_BRAWL */

#ifdef SCREEN_HAS_PORTRAIT
/* Render custom PORTRAIT status screen (split battery + 5-node BT halo arc). */
void keylog_canvas_render_portrait(lv_obj_t *canvas, const struct status_state *state,
                                   bool dark_mode);
#endif /* SCREEN_HAS_PORTRAIT */
