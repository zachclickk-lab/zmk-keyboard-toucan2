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
    PROC_MODE_COUNT,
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
 * Update Light/Dark polarity for the active procedural mode.
 * Returns true if the theme was toggled, or false if the active mode
 * repurposed &toggle_theme (e.g., falling_sand wind-gust clear).
 */
bool procedural_handle_toggle_theme(bool dark_mode);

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
