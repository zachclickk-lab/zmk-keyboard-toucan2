#pragma once

#include <lvgl.h>
#include <zephyr/kernel.h>
#include "keylog.h"
#include "util.h"

/*
 * Extensible central screen profiles.
 * Add or remove profiles before SCREEN_PROFILE_COUNT and keep `screen_profiles[]`
 * in widgets/screen.c in sync.
 */
enum nice_view_gem_profile_id {
    SCREEN_PROFILE_STATUS = 0,    /* Profile 1: Default WPM / Battery / Layer / BLE HUD */
    SCREEN_PROFILE_ANIMATION = 1, /* Profile 2: Full-screen 1-bit GIF animation(s) */

    /* --- Keypress Wall Showcase (4 label styles; theme toggled via &toggle_theme) --- */
    SCREEN_PROFILE_KEYLOG_6X8,
    SCREEN_PROFILE_KEYLOG_8X8,
    SCREEN_PROFILE_KEYLOG_6X8_SYM,
    SCREEN_PROFILE_KEYLOG_6X12_SYM,
    /* --- End Keypress Wall Showcase --- */

    /* --- 1-Bit Canvas Showcase (8 styles, shared buffer; theme toggled via &toggle_theme) --- */
    SCREEN_PROFILE_CANVAS_BADGES,
    SCREEN_PROFILE_CANVAS_RECEDE,
    SCREEN_PROFILE_CANVAS_CAD_HERO,
    SCREEN_PROFILE_CANVAS_CADENCE,
    SCREEN_PROFILE_CANVAS_RECEIPT,
    SCREEN_PROFILE_CANVAS_CRAWL,
    SCREEN_PROFILE_CANVAS_DANCING_BABY,
    SCREEN_PROFILE_BRAWL,
    /* --- End 1-Bit Canvas Showcase --- */

    SCREEN_PROFILE_PORTRAIT, /* Custom Portrait Status Screen (Split Battery + BT Halo Arc) */

    SCREEN_PROFILE_COUNT
};

struct zmk_widget_screen {
    sys_snode_t node;
    lv_obj_t *obj;
    lv_obj_t *canvas;
    lv_obj_t *anim_obj;
    struct keylog_widget keylog;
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
