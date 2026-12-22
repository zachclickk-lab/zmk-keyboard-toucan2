#pragma once

#include <lvgl.h>
#include <zephyr/kernel.h>
#include "screen_manifest_gen.h"
#ifdef SCREEN_HAS_KEYLOG_WIDGET
#include "keylog.h"
#endif
#include "util.h"

/*
 * Central screen profiles generated from screens.json via scripts/sync_screens.py.
 * Edit screens.json and run `python3 scripts/sync_screens.py` to add, remove, or reorder.
 */
enum nice_view_gem_profile_id {
    SCREEN_PROFILE_ENUM_ITEMS
    SCREEN_PROFILE_COUNT
};

struct zmk_widget_screen {
    sys_snode_t node;
    lv_obj_t *obj;
    lv_obj_t *canvas;
    lv_obj_t *anim_obj;
#ifdef SCREEN_HAS_KEYLOG_WIDGET
    struct keylog_widget keylog;
#endif
    lv_color_t cbuf[SCREEN_WIDTH * SCREEN_HEIGHT];
    struct status_state state;
};

int zmk_widget_screen_init(struct zmk_widget_screen *widget, lv_obj_t *parent);
lv_obj_t *zmk_widget_screen_obj(struct zmk_widget_screen *widget);

/* Advance active GIF animation modulo CUSTOM_ANIM_COUNT and restart playback. */
void next_custom_animation(void);

/* Thread-safe request to cycle through central screen profiles and GIF animations. */
void nice_view_gem_next_screen_request(void);

/* Thread-safe request to toggle Light/Dark polarity on typing profiles. */
void nice_view_gem_toggle_theme_request(void);
