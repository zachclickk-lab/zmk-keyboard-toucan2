#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/activity.h>
#include <zmk/battery.h>
#include <zmk/ble.h>
#include <zmk/display.h>
#include <zmk/display/widgets/battery_status.h>
#include <zmk/endpoints.h>
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/split_peripheral_status_changed.h>
#include <zmk/events/usb_conn_state_changed.h>
#include <zmk/events/wpm_state_changed.h>
#include <zmk/keymap.h>
#include <zmk/split/central.h>
#include <zmk/usb.h>
#include <zmk/wpm.h>

#if defined(CONFIG_TOUCAN_STATUS_SCREEN) && CONFIG_TOUCAN_STATUS_SCREEN == 2
#include "battery_arc.h"
#include "battery_arc_peripheral.h"
#include "chart.h"
#include "output_arc.h"
#include "profile_arc.h"
#else
#include "battery.h"
#include "battery_peripheral.h"
#include "output.h"
#include "profile.h"
#endif

#if defined(CONFIG_TOUCAN_STATUS_SCREEN) && CONFIG_TOUCAN_STATUS_SCREEN == 1
#include "layer_logo.h"
#elif defined(CONFIG_TOUCAN_STATUS_SCREEN) && CONFIG_TOUCAN_STATUS_SCREEN == 2
#include "layer_arc.h"
#else
#include "layer.h"
#endif

#include "../assets/custom_animations.h"
#include "keylog.h"
#include "screen.h"
#include "sleep.h"

static sys_slist_t widgets = SYS_SLIST_STATIC_INIT(&widgets);

#define MOUSE_LAYER_INDEX         4U   /* Layer 4 (MOUSE / "MOU") in config/toucan.keymap */
#define GIF_MIN_FRAME_INTERVAL_MS 140U /* ~7 FPS cap to prevent Sharp MIP SPI bus saturation */

/* Active screen profile and custom GIF animation state (managed on display work queue). */
static uint8_t active_profile =
    (CONFIG_NICE_VIEW_GEM_DEFAULT_PROFILE < SCREEN_PROFILE_COUNT)
        ? CONFIG_NICE_VIEW_GEM_DEFAULT_PROFILE
        : SCREEN_PROFILE_STATUS;
static uint8_t active_anim_idx = 0;
static bool is_anim_paused = false;
static bool is_mouse_layer_active = false;
static bool theme_dark = false; /* Runtime theme for typing profiles; resets to Light on boot */

static bool is_animation_playback_paused(void) {
    return is_anim_paused || is_mouse_layer_active;
}

#if (CONFIG_NICE_VIEW_GEM_ANIM_CYCLE_SEC > 0) && (CUSTOM_ANIM_COUNT > 1)
static lv_timer_t *anim_cycle_timer = NULL;
static int64_t last_anim_cycle_ms = 0;
#endif

/**
 * Extensible screen profile registry.
 *
 * - Canvas-based profiles set `.uses_canvas = true` and implement `.draw_canvas`
 *   to render onto `widget->canvas` (144x168).
 * - Widget-based profiles set `.uses_canvas = false` and use `.on_enter` / `.on_leave`
 *   to show, start, pause, or hide their LVGL objects.
 **/
struct screen_profile_ops {
    const char *name;
    bool uses_canvas;
    bool is_keylog;
    uint8_t keylog_style;
    void (*draw_canvas)(lv_obj_t *canvas, const struct status_state *state);
    void (*on_enter)(struct zmk_widget_screen *widget, uint8_t param);
    void (*on_leave)(struct zmk_widget_screen *widget);
};

static void draw_status_profile_canvas(lv_obj_t *canvas, const struct status_state *state) {
    draw_output_status(canvas, state);
#if defined(CONFIG_TOUCAN_STATUS_SCREEN) && CONFIG_TOUCAN_STATUS_SCREEN == 2
    draw_chart_status(canvas, state);
#endif
    draw_layer_status(canvas, state);
    draw_profile_status(canvas, state);
    draw_battery_status(canvas, state);
    draw_battery_peripheral_status(canvas, state);
}

static void configure_widget_animation(struct zmk_widget_screen *widget) {
    if (widget->anim_obj == NULL) {
        return;
    }

    const struct custom_anim_entry *entry = &custom_anims[active_anim_idx];
    uint32_t min_duration_ms = (uint32_t)entry->frame_count * GIF_MIN_FRAME_INTERVAL_MS;
    uint32_t duration_ms = CONFIG_NICE_VIEW_GEM_ANIMATION_MS;
    if (duration_ms < min_duration_ms) {
        duration_ms = min_duration_ms;
    }

    lv_anim_del(widget->anim_obj, NULL);

    lv_obj_set_size(widget->anim_obj, entry->width, entry->height);
    lv_obj_align(widget->anim_obj, LV_ALIGN_CENTER, 0, 0);
    lv_animimg_set_src(widget->anim_obj, entry->frames, entry->frame_count);
    lv_img_set_src(widget->anim_obj, entry->frames[0]);
    lv_animimg_set_duration(widget->anim_obj, duration_ms);
    lv_animimg_set_repeat_count(widget->anim_obj, LV_ANIM_REPEAT_INFINITE);

    if (active_profile == SCREEN_PROFILE_ANIMATION && !is_animation_playback_paused() &&
        !is_sleep_screen_active() && entry->frame_count > 1) {
        lv_animimg_start(widget->anim_obj);
    }
}

static void anim_profile_on_enter(struct zmk_widget_screen *widget, uint8_t param) {
    ARG_UNUSED(param);
    if (widget->anim_obj == NULL) {
        return;
    }
    lv_obj_clear_flag(widget->anim_obj, LV_OBJ_FLAG_HIDDEN);
    configure_widget_animation(widget);
}

static void anim_profile_on_leave(struct zmk_widget_screen *widget) {
    if (widget->anim_obj == NULL) {
        return;
    }
    lv_anim_del(widget->anim_obj, NULL);
    lv_obj_add_flag(widget->anim_obj, LV_OBJ_FLAG_HIDDEN);
}

static void keylog_profile_on_enter(struct zmk_widget_screen *widget, uint8_t style) {
    keylog_widget_enter(&widget->keylog, (enum keylog_style_id)style, theme_dark);
    keylog_widget_set_paused(&widget->keylog, is_animation_playback_paused());
}

static void keylog_profile_on_leave(struct zmk_widget_screen *widget) {
    keylog_widget_leave(&widget->keylog);
}

static void portrait_profile_on_enter(struct zmk_widget_screen *widget, uint8_t param) {
    ARG_UNUSED(param);
    keylog_widget_enter_portrait(&widget->keylog, &widget->state, theme_dark);
}

static void portrait_profile_on_leave(struct zmk_widget_screen *widget) {
    keylog_widget_leave(&widget->keylog);
}

#define KEYLOG_PROFILE_ENTRY(_name, _style)                                                        \
    {                                                                                              \
        .name = (_name),                                                                           \
        .uses_canvas = false,                                                                      \
        .is_keylog = true,                                                                         \
        .keylog_style = (uint8_t)(_style),                                                         \
        .draw_canvas = NULL,                                                                       \
        .on_enter = keylog_profile_on_enter,                                                       \
        .on_leave = keylog_profile_on_leave,                                                       \
    }

static const struct screen_profile_ops screen_profiles[SCREEN_PROFILE_COUNT] = {
    [SCREEN_PROFILE_STATUS] = {
        .name = "status",
        .uses_canvas = true,
        .is_keylog = false,
        .keylog_style = 0,
        .draw_canvas = draw_status_profile_canvas,
        .on_enter = NULL,
        .on_leave = NULL,
    },
    [SCREEN_PROFILE_ANIMATION] = {
        .name = "animation",
        .uses_canvas = false,
        .is_keylog = false,
        .keylog_style = 0,
        .draw_canvas = NULL,
        .on_enter = anim_profile_on_enter,
        .on_leave = anim_profile_on_leave,
    },

    /* --- Keypress Wall Showcase (delete unwanted entries here & in screen.h) --- */
    [SCREEN_PROFILE_KEYLOG_6X8] = KEYLOG_PROFILE_ENTRY("kl_6x8", KEYLOG_STYLE_6X8),
    [SCREEN_PROFILE_KEYLOG_8X8] = KEYLOG_PROFILE_ENTRY("kl_8x8", KEYLOG_STYLE_8X8),
    [SCREEN_PROFILE_KEYLOG_6X8_SYM] = KEYLOG_PROFILE_ENTRY("kl_6x8_sym", KEYLOG_STYLE_6X8_SYM),
    [SCREEN_PROFILE_KEYLOG_6X12_SYM] = KEYLOG_PROFILE_ENTRY("kl_6x12_sym", KEYLOG_STYLE_6X12_SYM),
    /* --- End Keypress Wall Showcase --- */

    /* --- 1-Bit Canvas Showcase (8 styles, shared buffer) --- */
    [SCREEN_PROFILE_CANVAS_BADGES] = KEYLOG_PROFILE_ENTRY("cv_badges", KEYLOG_STYLE_CANVAS_BADGES),
    [SCREEN_PROFILE_CANVAS_RECEDE] = KEYLOG_PROFILE_ENTRY("cv_recede", KEYLOG_STYLE_CANVAS_RECEDE),
    [SCREEN_PROFILE_CANVAS_CAD_HERO] =
        KEYLOG_PROFILE_ENTRY("cv_cad_hero", KEYLOG_STYLE_CANVAS_CAD_HERO),
    [SCREEN_PROFILE_CANVAS_CADENCE] =
        KEYLOG_PROFILE_ENTRY("cv_cadence", KEYLOG_STYLE_CANVAS_CADENCE),
    [SCREEN_PROFILE_CANVAS_RECEIPT] =
        KEYLOG_PROFILE_ENTRY("cv_receipt", KEYLOG_STYLE_CANVAS_RECEIPT),
    [SCREEN_PROFILE_CANVAS_CRAWL] = KEYLOG_PROFILE_ENTRY("cv_crawl", KEYLOG_STYLE_CANVAS_CRAWL),
    [SCREEN_PROFILE_CANVAS_DANCING_BABY] =
        KEYLOG_PROFILE_ENTRY("cv_baby", KEYLOG_STYLE_CANVAS_DANCING_BABY),
    [SCREEN_PROFILE_BRAWL] = KEYLOG_PROFILE_ENTRY("brawl", KEYLOG_STYLE_CANVAS_BRAWL),
    /* --- End 1-Bit Canvas Showcase --- */

    [SCREEN_PROFILE_PORTRAIT] = {
        .name = "portrait",
        .uses_canvas = false,
        .is_keylog = false,
        .keylog_style = 0,
        .draw_canvas = NULL,
        .on_enter = portrait_profile_on_enter,
        .on_leave = portrait_profile_on_leave,
    },
};

static void sync_cycle_timer_state(void) {
#if (CONFIG_NICE_VIEW_GEM_ANIM_CYCLE_SEC > 0) && (CUSTOM_ANIM_COUNT > 1)
    if (anim_cycle_timer == NULL) {
        return;
    }
    if (active_profile == SCREEN_PROFILE_ANIMATION && !is_animation_playback_paused() &&
        !is_sleep_screen_active()) {
        lv_timer_resume(anim_cycle_timer);
    } else {
        lv_timer_pause(anim_cycle_timer);
    }
#endif
}

static void draw_canvas_for_widget(struct zmk_widget_screen *widget) {
    if (widget->canvas == NULL) {
        return;
    }

    if (is_sleep_screen_active()) {
        fill_background(widget->canvas);
        draw_sleep_screen(widget->canvas);
        return;
    }

    const struct screen_profile_ops *ops = &screen_profiles[active_profile];
    if (!ops->uses_canvas || ops->draw_canvas == NULL) {
        return;
    }

    fill_background(widget->canvas);
    ops->draw_canvas(widget->canvas, &widget->state);
}

static void hide_all_non_canvas_widgets(struct zmk_widget_screen *widget) {
    anim_profile_on_leave(widget);
    keylog_profile_on_leave(widget);
}

static void apply_active_profile_to_widget(struct zmk_widget_screen *widget) {
    if (is_sleep_screen_active()) {
        hide_all_non_canvas_widgets(widget);
        lv_obj_clear_flag(widget->canvas, LV_OBJ_FLAG_HIDDEN);
        draw_canvas_for_widget(widget);
        return;
    }

    const struct screen_profile_ops *ops = &screen_profiles[active_profile];
    hide_all_non_canvas_widgets(widget);

    if (ops->uses_canvas) {
        lv_obj_clear_flag(widget->canvas, LV_OBJ_FLAG_HIDDEN);
        draw_canvas_for_widget(widget);
    } else {
        lv_obj_add_flag(widget->canvas, LV_OBJ_FLAG_HIDDEN);
        if (ops->on_enter != NULL) {
            ops->on_enter(widget, ops->keylog_style);
        }
    }
}

void next_custom_animation(void) {
    active_anim_idx = (active_anim_idx + 1U) % CUSTOM_ANIM_COUNT;
#if (CONFIG_NICE_VIEW_GEM_ANIM_CYCLE_SEC > 0) && (CUSTOM_ANIM_COUNT > 1)
    last_anim_cycle_ms = k_uptime_get();
    if (anim_cycle_timer != NULL) {
        lv_timer_reset(anim_cycle_timer);
    }
#endif

    struct zmk_widget_screen *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
        configure_widget_animation(widget);
    }
}

#if (CONFIG_NICE_VIEW_GEM_ANIM_CYCLE_SEC > 0) && (CUSTOM_ANIM_COUNT > 1)
static void anim_cycle_timer_cb(lv_timer_t *timer) {
    ARG_UNUSED(timer);
    if (active_profile == SCREEN_PROFILE_ANIMATION && !is_animation_playback_paused() &&
        !is_sleep_screen_active()) {
        next_custom_animation();
    }
}
#endif

static void cycle_screen_work_cb(struct k_work *work) {
    ARG_UNUSED(work);

    if (is_sleep_screen_active()) {
        return;
    }

    /*
     * Unified cycle order (15 profiles total):
     *   Profile 0 (Status HUD) -> Profile 1 (GIF 0..N-1)
     *   -> 4 Keypress Wall profiles -> 8 1-Bit Canvas profiles
     *   -> Portrait Status -> Profile 0 (Status HUD).
     */
    if (active_profile == SCREEN_PROFILE_ANIMATION &&
        (active_anim_idx + 1U) < CUSTOM_ANIM_COUNT) {
        next_custom_animation();
        return;
    }

    if (active_profile == SCREEN_PROFILE_ANIMATION) {
        active_anim_idx = 0;
    }

    active_profile = (active_profile + 1U) % SCREEN_PROFILE_COUNT;
#if (CONFIG_NICE_VIEW_GEM_ANIM_CYCLE_SEC > 0) && (CUSTOM_ANIM_COUNT > 1)
    if (active_profile == SCREEN_PROFILE_ANIMATION) {
        last_anim_cycle_ms = k_uptime_get();
        if (anim_cycle_timer != NULL) {
            lv_timer_reset(anim_cycle_timer);
        }
    }
#endif

    struct zmk_widget_screen *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
        apply_active_profile_to_widget(widget);
    }
    sync_cycle_timer_state();
}

K_WORK_DEFINE(cycle_screen_work, cycle_screen_work_cb);

void nice_view_gem_next_screen_request(void) {
    if (zmk_display_is_initialized()) {
        k_work_submit_to_queue(zmk_display_work_q(), &cycle_screen_work);
    }
}

static void toggle_theme_work_cb(struct k_work *work) {
    ARG_UNUSED(work);

    if (is_sleep_screen_active()) {
        return;
    }

    theme_dark = !theme_dark;

    /* Apply theme_dark to typing/keylog profiles and PORTRAIT; leave Status/Animation untouched. */
    if (active_profile == SCREEN_PROFILE_PORTRAIT) {
        struct zmk_widget_screen *widget;
        SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
            keylog_widget_set_portrait_theme(&widget->keylog, &widget->state, theme_dark, true);
        }
        return;
    }

    if (!screen_profiles[active_profile].is_keylog) {
        return;
    }

    struct zmk_widget_screen *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
        keylog_widget_set_theme(&widget->keylog, theme_dark, true);
    }
}

K_WORK_DEFINE(toggle_theme_work, toggle_theme_work_cb);

void nice_view_gem_toggle_theme_request(void) {
    if (zmk_display_is_initialized()) {
        k_work_submit_to_queue(zmk_display_work_q(), &toggle_theme_work);
    }
}

/**
 * Keylog live refresh dispatch (event-driven only; zero blinking timer)
 **/
static void keylog_refresh_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    if (is_sleep_screen_active() || !screen_profiles[active_profile].is_keylog) {
        return;
    }
    struct zmk_widget_screen *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
        keylog_widget_refresh(&widget->keylog);
    }
}

K_WORK_DEFINE(keylog_refresh_work, keylog_refresh_work_cb);

static void on_keylog_history_updated(void) {
    if (zmk_display_is_initialized()) {
        k_work_submit_to_queue(zmk_display_work_q(), &keylog_refresh_work);
    }
}

/**
 * Battery status (Central / Left)
 **/
static void set_battery_status(struct zmk_widget_screen *widget,
                               struct battery_status_state state) {
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    widget->state.charging = state.usb_present;
#endif
    widget->state.battery = state.level;
    if (active_profile == SCREEN_PROFILE_PORTRAIT && !is_sleep_screen_active()) {
        keylog_widget_refresh_portrait(&widget->keylog, &widget->state);
        return;
    }
    draw_canvas_for_widget(widget);
}

static void battery_status_update_cb(struct battery_status_state state) {
    struct zmk_widget_screen *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_battery_status(widget, state); }
}

static struct battery_status_state battery_status_get_state(const zmk_event_t *eh) {
    const struct zmk_battery_state_changed *ev = as_zmk_battery_state_changed(eh);

    return (struct battery_status_state){
        .level = (ev != NULL) ? ev->state_of_charge : zmk_battery_state_of_charge(),
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
        .usb_present = zmk_usb_is_powered(),
#endif
    };
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_battery_status, struct battery_status_state,
                            battery_status_update_cb, battery_status_get_state);

ZMK_SUBSCRIPTION(widget_battery_status, zmk_battery_state_changed);
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
ZMK_SUBSCRIPTION(widget_battery_status, zmk_usb_conn_state_changed);
#endif

/**
 * Battery status (Peripheral / Right)
 **/
static void set_battery_peripheral_status(struct zmk_widget_screen *widget,
                                          struct battery_peripheral_status_state state) {
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    widget->state.charging_p = state.usb_present;
#endif

    uint8_t level = 0;
    zmk_split_central_get_peripheral_battery_level(0, &level);

    widget->state.battery_p = level;
    if (active_profile == SCREEN_PROFILE_PORTRAIT && !is_sleep_screen_active()) {
        keylog_widget_refresh_portrait(&widget->keylog, &widget->state);
        return;
    }
    draw_canvas_for_widget(widget);
}

static void battery_peripheral_status_update_cb(struct battery_peripheral_status_state state) {
    struct zmk_widget_screen *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
        set_battery_peripheral_status(widget, state);
    }
}

static struct battery_peripheral_status_state
battery_peripheral_status_get_state(const zmk_event_t *eh) {
    const struct zmk_peripheral_battery_state_changed *ev =
        as_zmk_peripheral_battery_state_changed(eh);

    return (struct battery_peripheral_status_state){
        .level = (ev != NULL) ? ev->state_of_charge : 0,
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
        .usb_present = zmk_usb_is_powered(),
#endif
    };
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_battery_peripheral_status,
                            struct battery_peripheral_status_state,
                            battery_peripheral_status_update_cb,
                            battery_peripheral_status_get_state);

ZMK_SUBSCRIPTION(widget_battery_peripheral_status, zmk_peripheral_battery_state_changed);

/**
 * Layer status (also auto-pauses GIF playback while Mouse layer is active)
 **/
static void sync_mouse_layer_pause_state(bool mouse_active) {
    if (is_mouse_layer_active == mouse_active) {
        return;
    }
    is_mouse_layer_active = mouse_active;
    bool paused = is_animation_playback_paused();

    struct zmk_widget_screen *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
        if (widget->anim_obj != NULL) {
            if (paused) {
                lv_anim_del(widget->anim_obj, NULL);
            } else if (active_profile == SCREEN_PROFILE_ANIMATION &&
                       !is_sleep_screen_active() &&
                       custom_anims[active_anim_idx].frame_count > 1) {
                lv_animimg_start(widget->anim_obj);
            }
        }
        keylog_widget_set_paused(&widget->keylog, paused);
    }
    sync_cycle_timer_state();
}

static void set_layer_status(struct zmk_widget_screen *widget, struct layer_status_state state) {
    ARG_UNUSED(state);
    widget->state.layer_index = zmk_keymap_highest_layer_active();
    draw_canvas_for_widget(widget);
}

static void layer_status_update_cb(struct layer_status_state state) {
    sync_mouse_layer_pause_state(zmk_keymap_layer_active(MOUSE_LAYER_INDEX));

    struct zmk_widget_screen *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_layer_status(widget, state); }
}

static struct layer_status_state layer_status_get_state(const zmk_event_t *eh) {
    ARG_UNUSED(eh);
    return (struct layer_status_state){
        .index = zmk_keymap_highest_layer_active(),
    };
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_layer_status, struct layer_status_state, layer_status_update_cb,
                            layer_status_get_state);

ZMK_SUBSCRIPTION(widget_layer_status, zmk_layer_state_changed);

/**
 * Output status
 **/
static void set_output_status(struct zmk_widget_screen *widget,
                              const struct output_status_state *state) {
    widget->state.selected_endpoint = state->selected_endpoint;
    widget->state.active_profile_index = state->active_profile_index;
    widget->state.active_profile_connected = state->active_profile_connected;
    widget->state.active_profile_bonded = state->active_profile_bonded;

    if (active_profile == SCREEN_PROFILE_PORTRAIT && !is_sleep_screen_active()) {
        keylog_widget_refresh_portrait(&widget->keylog, &widget->state);
        return;
    }
    draw_canvas_for_widget(widget);
}

static void output_status_update_cb(struct output_status_state state) {
    struct zmk_widget_screen *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_output_status(widget, &state); }
}

static struct output_status_state output_status_get_state(const zmk_event_t *eh) {
    ARG_UNUSED(eh);
    return (struct output_status_state){
        .selected_endpoint = zmk_endpoints_selected(),
        .active_profile_index = zmk_ble_active_profile_index(),
        .active_profile_connected = zmk_ble_active_profile_is_connected(),
        .active_profile_bonded = !zmk_ble_active_profile_is_open(),
    };
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_output_status, struct output_status_state,
                            output_status_update_cb, output_status_get_state);
ZMK_SUBSCRIPTION(widget_output_status, zmk_endpoint_changed);

#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
ZMK_SUBSCRIPTION(widget_output_status, zmk_usb_conn_state_changed);
#endif
#if defined(CONFIG_ZMK_BLE)
ZMK_SUBSCRIPTION(widget_output_status, zmk_ble_active_profile_changed);
#endif

/**
 * Activity state handling (battery protection + keylog privacy auto-wipe)
 **/
static atomic_t pending_activity_state = ATOMIC_INIT(ZMK_ACTIVITY_ACTIVE);

static void activity_display_work_cb(struct k_work *work) {
    ARG_UNUSED(work);
    enum zmk_activity_state state = (enum zmk_activity_state)atomic_get(&pending_activity_state);
    struct zmk_widget_screen *widget;

    if (state == ZMK_ACTIVITY_IDLE) {
        is_anim_paused = true;
        keylog_history_clear();
        SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
            if (widget->anim_obj != NULL) {
                lv_anim_del(widget->anim_obj, NULL);
            }
            if (screen_profiles[active_profile].is_keylog) {
                keylog_widget_set_paused(&widget->keylog, true);
                keylog_widget_refresh(&widget->keylog);
            }
        }
        sync_cycle_timer_state();
    } else if (state == ZMK_ACTIVITY_ACTIVE) {
        bool was_sleeping = is_sleep_screen_active();
        set_sleep_screen_active(false);
        is_anim_paused = false;

#if (CONFIG_NICE_VIEW_GEM_ANIM_CYCLE_SEC > 0) && (CUSTOM_ANIM_COUNT > 1)
        if (active_profile == SCREEN_PROFILE_ANIMATION &&
            (k_uptime_get() - last_anim_cycle_ms) >=
                ((int64_t)CONFIG_NICE_VIEW_GEM_ANIM_CYCLE_SEC * 1000LL)) {
            next_custom_animation();
        }
#endif

        SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
            keylog_widget_set_paused(&widget->keylog, is_animation_playback_paused());
            if (was_sleeping) {
                apply_active_profile_to_widget(widget);
            } else if (active_profile == SCREEN_PROFILE_ANIMATION &&
                       !is_animation_playback_paused()) {
                configure_widget_animation(widget);
            }
        }
        sync_cycle_timer_state();
    }
}

K_WORK_DEFINE(activity_display_work, activity_display_work_cb);

static int display_activity_event_handler(const zmk_event_t *eh) {
    struct zmk_activity_state_changed *ev = as_zmk_activity_state_changed(eh);
    if (ev == NULL) {
        return -ENOTSUP;
    }

    switch (ev->state) {
    case ZMK_ACTIVITY_ACTIVE:
    case ZMK_ACTIVITY_IDLE:
        atomic_set(&pending_activity_state, (atomic_val_t)ev->state);
        if (zmk_display_is_initialized()) {
            k_work_submit_to_queue(zmk_display_work_q(), &activity_display_work);
        }
        break;

    case ZMK_ACTIVITY_SLEEP: {
        is_anim_paused = true;
        keylog_history_clear();
        set_sleep_screen_active(true);
        sync_cycle_timer_state();

        struct zmk_widget_screen *widget;
        SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
            apply_active_profile_to_widget(widget);
        }
        /* Flush sleep screen synchronously before MCU enters deep sleep. */
        lv_task_handler();
        lv_refr_now(NULL);
        break;
    }
    default:
        break;
    }
    return 0;
}

ZMK_LISTENER(nice_view_gem_display, display_activity_event_handler);
ZMK_SUBSCRIPTION(nice_view_gem_display, zmk_activity_state_changed);

#if defined(CONFIG_TOUCAN_STATUS_SCREEN) && CONFIG_TOUCAN_STATUS_SCREEN == 2
/**
 * WPM chart status
 **/
static void set_chart_status(struct zmk_widget_screen *widget, struct chart_status_state state) {
    widget->state.wpm = state.wpm;
    draw_canvas_for_widget(widget);
}

static void chart_status_update_cb(struct chart_status_state state) {
    struct zmk_widget_screen *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_chart_status(widget, state); }
}

static struct chart_status_state chart_status_get_state(const zmk_event_t *eh) {
    const struct zmk_wpm_state_changed *ev = as_zmk_wpm_state_changed(eh);
    return (struct chart_status_state){
        .wpm = (ev != NULL) ? ev->state : zmk_wpm_get_state(),
    };
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_chart_status, struct chart_status_state, chart_status_update_cb,
                            chart_status_get_state);
ZMK_SUBSCRIPTION(widget_chart_status, zmk_wpm_state_changed);
#endif

/**
 * Initialization
 **/
int zmk_widget_screen_init(struct zmk_widget_screen *widget, lv_obj_t *parent) {
    widget->obj = lv_obj_create(parent);
    lv_obj_set_size(widget->obj, SCREEN_WIDTH, SCREEN_HEIGHT);
    lv_obj_set_style_bg_color(widget->obj, LVGL_BACKGROUND, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(widget->obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_pad_all(widget->obj, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(widget->obj, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(widget->obj, 0, LV_PART_MAIN);
    lv_obj_clear_flag(widget->obj, LV_OBJ_FLAG_SCROLLABLE);

    widget->canvas = lv_canvas_create(widget->obj);
    lv_obj_align(widget->canvas, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_canvas_set_buffer(widget->canvas, widget->cbuf, SCREEN_WIDTH, SCREEN_HEIGHT,
                         LV_IMG_CF_TRUE_COLOR);

    widget->anim_obj = lv_animimg_create(widget->obj);
    lv_obj_set_style_pad_all(widget->anim_obj, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(widget->anim_obj, 0, LV_PART_MAIN);
    configure_widget_animation(widget);

    keylog_widget_init(&widget->keylog, widget->obj);
    keylog_set_notify_cb(on_keylog_history_updated);

    sys_slist_append(&widgets, &widget->node);

    widget_battery_status_init();
    widget_battery_peripheral_status_init();
    widget_layer_status_init();
    widget_output_status_init();

#if defined(CONFIG_TOUCAN_STATUS_SCREEN) && CONFIG_TOUCAN_STATUS_SCREEN == 2
    widget_chart_status_init();
#endif

#if (CONFIG_NICE_VIEW_GEM_ANIM_CYCLE_SEC > 0) && (CUSTOM_ANIM_COUNT > 1)
    if (anim_cycle_timer == NULL) {
        last_anim_cycle_ms = k_uptime_get();
        anim_cycle_timer = lv_timer_create(
            anim_cycle_timer_cb, (uint32_t)CONFIG_NICE_VIEW_GEM_ANIM_CYCLE_SEC * 1000U, NULL);
    }
#endif

    apply_active_profile_to_widget(widget);
    sync_cycle_timer_state();

    return 0;
}

lv_obj_t *zmk_widget_screen_obj(struct zmk_widget_screen *widget) { return widget->obj; }
