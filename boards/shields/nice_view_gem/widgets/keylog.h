#pragma once

#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * 10 keypress wall showcase styles (5 layouts x Light/Dark).
 * Grouped cleanly so unwanted styles can be removed in a single edit.
 */
enum keylog_style_id {
    KEYLOG_STYLE_6X8_LIGHT = 0,
    KEYLOG_STYLE_6X8_DARK,
    KEYLOG_STYLE_8X8_LIGHT,
    KEYLOG_STYLE_8X8_DARK,
    KEYLOG_STYLE_6X12_LIGHT,
    KEYLOG_STYLE_6X12_DARK,
    KEYLOG_STYLE_4X6_LIGHT,
    KEYLOG_STYLE_4X6_DARK,
    KEYLOG_STYLE_SYM_LIGHT,
    KEYLOG_STYLE_SYM_DARK,
    KEYLOG_STYLE_COUNT
};

struct keylog_widget {
    lv_obj_t *container;
    lv_obj_t *wall_lbl;
    lv_obj_t *cursor_lbl;
    lv_obj_t *toast_lbl;
    lv_timer_t *toast_timer;
    enum keylog_style_id style;
    bool visible;
};

/* Initialize shared LVGL container (144x168) for keylog showcase profiles. */
void keylog_widget_init(struct keylog_widget *kw, lv_obj_t *parent);

/* Show the keylog wall in the requested style (with 1-second profile toast). */
void keylog_widget_enter(struct keylog_widget *kw, enum keylog_style_id style);

/* Hide the keylog wall and cancel any active toast timer. */
void keylog_widget_leave(struct keylog_widget *kw);

/* Re-render the active keylog wall from the shared 512-event ring buffer. */
void keylog_widget_refresh(struct keylog_widget *kw);

/* Wipe the keystroke ring buffer (called on IDLE / SLEEP for privacy). */
void keylog_history_clear(void);

/* Register a callback invoked (from system work queue) when a new key is logged. */
typedef void (*keylog_notify_cb_t)(void);
void keylog_set_notify_cb(keylog_notify_cb_t cb);
