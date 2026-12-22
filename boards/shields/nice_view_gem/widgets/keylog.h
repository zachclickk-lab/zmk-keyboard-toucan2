#pragma once

#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>

#include "screen_manifest_gen.h"

struct status_state;

#ifdef SCREEN_HAS_KEYLOG
/*
 * Keystroke token types recorded in the shared 512-event ring buffer.
 */
enum keylog_token_kind {
    KEYLOG_TOK_CHAR = 0,
    KEYLOG_TOK_SPACE,
    KEYLOG_TOK_ENTER,
    KEYLOG_TOK_BSPC,
    KEYLOG_TOK_TAB,
    KEYLOG_TOK_ESC,
    KEYLOG_TOK_DEL,
    KEYLOG_TOK_CTRL,
    KEYLOG_TOK_ALT,
    KEYLOG_TOK_GUI,
    KEYLOG_TOK_UP,
    KEYLOG_TOK_DOWN,
    KEYLOG_TOK_LEFT,
    KEYLOG_TOK_RIGHT,
};

struct keylog_event {
    uint8_t kind;
    char ch;
    uint16_t delta_ms;
    bool struck;
};

/*
 * Active keypress wall & 1-bit canvas styles generated from screens.json.
 * Theme polarity is controlled dynamically at runtime via `theme_dark` / `&toggle_theme`.
 */
enum keylog_style_id {
    SCREEN_KEYLOG_STYLE_ENUM_ITEMS
    KEYLOG_STYLE_COUNT
};
#endif /* SCREEN_HAS_KEYLOG */

#ifdef SCREEN_HAS_KEYLOG_WIDGET
struct keylog_widget {
    lv_obj_t *container;
#ifdef SCREEN_HAS_KEYLOG_LABEL
    lv_obj_t *wall_lbl;
    lv_obj_t *cursor_lbl;
#endif
#ifdef SCREEN_HAS_SHARED_CANVAS
    lv_obj_t *canvas;
#endif
    lv_obj_t *toast_lbl;
    lv_timer_t *toast_timer;
#ifdef SCREEN_ENABLE_DANCING_BABY
    lv_timer_t *baby_timer;
#endif
#ifdef SCREEN_HAS_KEYLOG
    enum keylog_style_id style;
    bool anim_paused;
#endif
    bool dark_mode;
    bool visible;
};

/* Initialize shared LVGL container (144x168) for keylog/portrait showcase profiles. */
void keylog_widget_init(struct keylog_widget *kw, lv_obj_t *parent);

/* Hide the showcase container and cancel any active toast/animation timers. */
void keylog_widget_leave(struct keylog_widget *kw);
#endif /* SCREEN_HAS_KEYLOG_WIDGET */

#ifdef SCREEN_HAS_KEYLOG
/* Show the keylog wall in the requested style and theme (with 1-second profile toast). */
void keylog_widget_enter(struct keylog_widget *kw, enum keylog_style_id style, bool dark_mode);

/* Update runtime Light/Dark polarity on an active keylog wall (optionally showing toast). */
void keylog_widget_set_theme(struct keylog_widget *kw, bool dark_mode, bool show_toast);

/* Pause or resume any active canvas animation timer (e.g., on IDLE / ACTIVE). */
void keylog_widget_set_paused(struct keylog_widget *kw, bool paused);

/* Re-render the active keylog wall from the shared 512-event ring buffer. */
void keylog_widget_refresh(struct keylog_widget *kw);

/* Wipe the keystroke ring buffer (called on IDLE / SLEEP for privacy). */
void keylog_history_clear(void);

/* Register a callback invoked (from system work queue) when a new key is logged. */
typedef void (*keylog_notify_cb_t)(void);
void keylog_set_notify_cb(keylog_notify_cb_t cb);

/* Thread-safe read accessors for the shared keystroke ring buffer (used by keylog_canvas). */
void keylog_ring_lock(void);
void keylog_ring_unlock(void);
uint16_t keylog_ring_count_locked(void);
const struct keylog_event *keylog_ring_get_oldest_locked(uint16_t idx);
const struct keylog_event *keylog_ring_get_newest_locked(uint16_t rev_idx);
#endif /* SCREEN_HAS_KEYLOG */

#ifdef SCREEN_HAS_PORTRAIT
/* Portrait status profile helpers (reuses shared 1-bit canvas & 1s toast, zero timers). */
void keylog_widget_enter_portrait(struct keylog_widget *kw, const struct status_state *state,
                                  bool dark_mode);
void keylog_widget_refresh_portrait(struct keylog_widget *kw, const struct status_state *state);
void keylog_widget_set_portrait_theme(struct keylog_widget *kw, const struct status_state *state,
                                      bool dark_mode, bool show_toast);
#endif /* SCREEN_HAS_PORTRAIT */

#ifdef SCREEN_HAS_PROCEDURAL
/* Procedural 1-bit mode container/canvas helpers (reuses shared 1-bit canvas & 1s toast). */
void keylog_widget_enter_procedural(struct keylog_widget *kw, uint8_t mode_id,
                                    const struct status_state *state, bool dark_mode, bool paused,
                                    const char *toast_text);
void keylog_widget_leave_procedural(struct keylog_widget *kw);
bool keylog_widget_toggle_procedural_theme(struct keylog_widget *kw, bool dark_mode,
                                           bool show_toast);
#endif /* SCREEN_HAS_PROCEDURAL */
