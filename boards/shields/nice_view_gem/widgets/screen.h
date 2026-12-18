#pragma once

#include <lvgl.h>
#include <zephyr/kernel.h>
#include "util.h"

/*
 * Extensible central screen profiles.
 * Add future custom screen profiles before SCREEN_PROFILE_COUNT and register
 * their descriptor in `screen_profiles[]` inside widgets/screen.c.
 */
enum nice_view_gem_profile_id {
    SCREEN_PROFILE_STATUS = 0,    /* Profile 1: Default WPM / Battery / Layer / BLE HUD */
    SCREEN_PROFILE_ANIMATION = 1, /* Profile 2: Full-screen 1-bit GIF animation(s) */
    SCREEN_PROFILE_COUNT
};

struct zmk_widget_screen {
    sys_snode_t node;
    lv_obj_t *obj;
    lv_obj_t *canvas;
    lv_obj_t *anim_obj;
    lv_color_t cbuf[SCREEN_WIDTH * SCREEN_HEIGHT];
    struct status_state state;
};

int zmk_widget_screen_init(struct zmk_widget_screen *widget, lv_obj_t *parent);
lv_obj_t *zmk_widget_screen_obj(struct zmk_widget_screen *widget);

/* Advance active GIF animation modulo CUSTOM_ANIM_COUNT and restart playback. */
void next_custom_animation(void);

/* Thread-safe request to cycle through central screen profiles and GIF animations. */
void nice_view_gem_next_screen_request(void);
