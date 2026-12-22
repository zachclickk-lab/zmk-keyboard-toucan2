#pragma once

#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>

#include "screen_manifest_gen.h"

struct status_state;

#ifdef SCREEN_HAS_PROCEDURAL

enum procedural_mode_id {
    PROC_MODE_SEISMOGRAPH = 0,
    PROC_MODE_ODOMETER_WPM,
    PROC_MODE_FALLING_SAND,
    PROC_MODE_HEATMAP_36,
    PROC_MODE_CAVE_FORMATIONS,
    PROC_MODE_COUNT,
};

enum procedural_theme_result {
    PROC_THEME_REPURPOSED = 0, /* Mode repurposed &toggle_theme (e.g., falling_sand wind gust) */
    PROC_THEME_TOGGLED,        /* Normal Light/Dark theme inversion */
    PROC_THEME_RESET,          /* Double-tap reset of session counters (theme restored) */
};

/*
 * Enter a procedural 1-bit display mode using the shared 144x168 canvas.
 * Must be called from the ZMK display work queue.
 */
void procedural_enter(lv_obj_t *canvas, enum procedural_mode_id mode,
                      const struct status_state *state, bool dark_mode, bool paused);

/*
 * Leave the active procedural mode and cancel all delayable timers immediately.
 * Must be called from the ZMK display work queue.
 */
void procedural_leave(void);

/*
 * Handle &toggle_theme for the active procedural mode:
 * - falling_sand: triggers wind-gust clear (returns PROC_THEME_REPURPOSED)
 * - odometer_wpm / heatmap_36 / cave_formations: single tap toggles theme
 *   (PROC_THEME_TOGGLED); double tap within 450 ms resets mode state (PROC_THEME_RESET)
 * - seismograph: toggles theme (PROC_THEME_TOGGLED)
 */
enum procedural_theme_result procedural_handle_toggle_theme(bool dark_mode);

/*
 * Pause or resume procedural timers (e.g., Mouse layer active or ZMK IDLE/SLEEP).
 * Must be called from the ZMK display work queue.
 */
void procedural_set_paused(bool paused);

/*
 * Notify the active procedural mode that layer, battery, or BLE status changed.
 * Must be called from the ZMK display work queue.
 */
void procedural_on_layer_changed(const struct status_state *state);
void procedural_on_status_changed(const struct status_state *state);

#endif /* SCREEN_HAS_PROCEDURAL */
