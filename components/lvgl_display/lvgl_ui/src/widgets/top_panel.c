#include "widgets/top_panel.h"

#include <stdint.h>

#include "esp_err.h"
#include "widgets/insert_wifi.h"
#include "widgets/pull_tab.h"
#include "widgets/status_bar.h"
#include "widgets/top_panel/top_panel_config.h"
#include "widgets/ui_components.h"
#include "widgets/ui_theme.h"
#include "wifi_manager.h"

#define STATUS_BAR_HEIGHT           25
#define TOP_PULL_ZONE_HEIGHT         STATUS_BAR_HEIGHT
#define PANEL_ANIMATION_MS          280
#define PULL_TAB_WIDTH              72
#define PULL_TAB_HEIGHT             25
/* Place the pull-tab's top stroke directly over the panel's bottom keyline. */
#define PULL_TAB_BOTTOM_OVERHANG    UI_BORDER_WIDTH
#define MASTER_PREVIEW_HEIGHT       32

static lv_obj_t *s_top_panel;
static lv_obj_t *s_pull_tab;
static lv_obj_t *s_status_bar;
static lv_obj_t *s_status_pull_tab;
static int32_t s_panel_height;
static int32_t s_panel_open_y;
static int32_t s_panel_closed_y;
static bool s_panel_open;
static bool s_strip_press_started;

static void top_panel_connect_requested(const char *ssid, const char *password)
{
    esp_err_t error = wifi_manager_connect(ssid, password);
    if (error == ESP_ERR_INVALID_STATE) {
        simple_ui_set_wifi_status("A Wi-Fi connection is already in progress.",
                                  SIMPLE_UI_WIFI_BUSY);
    } else if (error != ESP_OK) {
        simple_ui_set_wifi_status("Could not start the Wi-Fi connection.",
                                  SIMPLE_UI_WIFI_ERROR);
    }

    if (error == ESP_OK) {
        top_panel_config_refresh();
    }
}

static void set_panel_y(void *object, int32_t panel_y)
{
    lv_obj_t *panel = (lv_obj_t *)object;
    if (panel != NULL) {
        lv_obj_set_y(panel, panel_y);
    }
    if (s_pull_tab != NULL) {
        lv_obj_set_y(s_pull_tab,
                     panel_y + s_panel_height - PULL_TAB_BOTTOM_OVERHANG);
    }
}

static void top_panel_animation_completed_cb(lv_anim_t *animation)
{
    const bool hide_on_finish = (bool)(intptr_t)animation->user_data;

    if (hide_on_finish) {
        lv_obj_set_hidden((lv_obj_t *)animation->var, true);
        if (s_pull_tab != NULL) {
            lv_obj_set_hidden(s_pull_tab, true);
        }
        if (s_status_pull_tab != NULL) {
            lv_obj_set_hidden(s_status_pull_tab, false);
        }
        /* Restore the complete status bar only after the drawer has fully
         * retracted, so it never overlaps the open configuration surface. */
        if (s_status_bar != NULL) {
            lv_obj_set_hidden(s_status_bar, false);
        }
        s_panel_open = false;
    } else {
        if (s_status_pull_tab != NULL) {
            lv_obj_set_hidden(s_status_pull_tab, true);
        }
        if (s_pull_tab != NULL) {
            lv_obj_set_hidden(s_pull_tab, false);
        }
        /* The overlay now completely covers the status bar, so remove the
         * underlying widget from view only after the opening animation. */
        if (s_status_bar != NULL) {
            lv_obj_set_hidden(s_status_bar, true);
        }
        s_panel_open = true;
    }
}

static void animate_top_panel_to_y(int32_t target_y, bool hide_on_finish)
{
    if (s_top_panel == NULL) {
        return;
    }

    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, s_top_panel);
    lv_anim_set_exec_cb(&animation, set_panel_y);
    lv_anim_set_values(&animation, lv_obj_get_y(s_top_panel), target_y);
    lv_anim_set_duration(&animation, PANEL_ANIMATION_MS);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&animation, top_panel_animation_completed_cb);
    lv_anim_set_user_data(&animation, (void *)(intptr_t)hide_on_finish);
    lv_anim_start(&animation);
}

static void show_top_panel(void)
{
    if (s_top_panel == NULL) {
        return;
    }

    /* The drawer expands into the status bar's former 25px strip. The
     * status bar remains underneath the overlay until the animation ends. */
    lv_obj_set_hidden(s_top_panel, false);
    if (s_status_pull_tab != NULL) {
        lv_obj_set_hidden(s_status_pull_tab, true);
    }
    if (s_pull_tab != NULL) {
        lv_obj_set_hidden(s_pull_tab, false);
    }
    /* config_show_page() refreshes the newly revealed panel subtree. */
    top_panel_config_show_main();
    animate_top_panel_to_y(s_panel_open_y, false);
}

static void hide_top_panel(void)
{
    if (s_top_panel != NULL) {
        /* A Wi-Fi keyboard lives on the display's top layer. Hide it and
         * reset the active sub-page before retracting the configuration drawer. */
        top_panel_config_show_main();
        animate_top_panel_to_y(s_panel_closed_y, true);
    }
}

static void panel_handle_pressed_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_PRESSED) {
        return;
    }

    /* The pull handles are small touch targets. Act on touch-down instead of
     * waiting for LV_EVENT_CLICKED, which LVGL suppresses after even a small
     * pointer movement. Use a fixed action per handle so its release cannot
     * immediately toggle the panel back. */
    if (lv_event_get_target(event) == s_status_pull_tab) {
        show_top_panel();
    } else if (lv_event_get_target(event) == s_pull_tab) {
        hide_top_panel();
    }
}

static void top_panel_gesture_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_GESTURE) {
        return;
    }

    lv_indev_t *indev = lv_indev_active();
    if (indev != NULL && lv_indev_get_gesture_dir(indev) == LV_DIR_TOP) {
        hide_top_panel();
    }
}

static void top_strip_gesture_event_cb(lv_event_t *event)
{
    const lv_event_code_t event_code = lv_event_get_code(event);

    if (event_code == LV_EVENT_PRESSED) {
        s_strip_press_started = true;
    } else if (event_code == LV_EVENT_RELEASED ||
               event_code == LV_EVENT_PRESS_LOST) {
        s_strip_press_started = false;
    } else if (event_code == LV_EVENT_GESTURE) {
        if (!s_strip_press_started) {
            return;
        }

        lv_indev_t *indev = lv_indev_active();
        if (indev != NULL &&
            lv_indev_get_gesture_dir(indev) == LV_DIR_BOTTOM) {
            show_top_panel();
        }

        s_strip_press_started = false;
    }
}

/* Keep swipe-down discoverable along the top edge without covering the
 * centered, always-visible SVG pull tab. */
static void create_top_swipe_zones(lv_obj_t *screen_root, int32_t display_width)
{
    const int32_t side_width = (display_width - PULL_TAB_WIDTH) / 2;
    if (side_width <= 0) {
        return;
    }

    for (int i = 0; i < 2; ++i) {
        lv_obj_t *zone = lv_obj_create(screen_root);
        lv_obj_set_size(zone, side_width, TOP_PULL_ZONE_HEIGHT);
        lv_obj_set_pos(zone, i == 0 ? 0 : (display_width - side_width), 0);
        lv_obj_set_style_bg_opa(zone, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(zone, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(zone, 0, LV_PART_MAIN);
        lv_obj_set_clickable(zone, true);
        lv_obj_set_scrollable(zone, false);
        lv_obj_set_scroll_chain(zone, false);
        lv_obj_set_gesture_bubble(zone, false);

        lv_obj_add_event_cb(zone, top_strip_gesture_event_cb,
                            LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(zone, top_strip_gesture_event_cb,
                            LV_EVENT_PRESS_LOST, NULL);
        lv_obj_add_event_cb(zone, top_strip_gesture_event_cb,
                            LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(zone, top_strip_gesture_event_cb,
                            LV_EVENT_GESTURE, NULL);
    }
}

void top_panel_init(lv_obj_t *screen_root)
{
    if (screen_root == NULL || s_top_panel != NULL) {
        return;
    }

    lv_obj_set_press_lock(screen_root, true);

    lv_display_t *display = lv_display_get_default();
    if (display == NULL) {
        return;
    }

    lv_obj_t *top_layer = lv_display_get_layer_top(display);
    if (top_layer == NULL) {
        return;
    }

    const int32_t display_height = lv_display_get_vertical_resolution(display);
    const int32_t display_width = lv_display_get_horizontal_resolution(display);
    if (display_height <= MASTER_PREVIEW_HEIGHT + PULL_TAB_HEIGHT) {
        return;
    }

    /* When open, the drawer covers the entire top area, including the
     * status-bar strip, while preserving the master-screen preview below. */
    s_panel_height = display_height - MASTER_PREVIEW_HEIGHT;
    s_panel_open_y = 0;
    s_panel_closed_y = s_panel_open_y - s_panel_height;

    s_top_panel = lv_obj_create(top_layer);
    lv_obj_set_size(s_top_panel, display_width, s_panel_height);
    lv_obj_set_pos(s_top_panel, 0, s_panel_closed_y);
    lv_obj_set_style_bg_color(s_top_panel, lv_color_hex(UI_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_top_panel, LV_OPA_COVER, LV_PART_MAIN);
    /* A subtle lower edge separates the drawer from the content beneath it.
     * LVGL supports selecting individual border sides, so the other three
     * edges remain completely clean. */
    lv_obj_set_style_border_width(s_top_panel, UI_BORDER_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_border_side(s_top_panel, LV_BORDER_SIDE_BOTTOM, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_top_panel,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_radius(s_top_panel, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_top_panel, 0, LV_PART_MAIN);
    lv_obj_set_clickable(s_top_panel, true);
    lv_obj_set_scrollable(s_top_panel, false);
    lv_obj_set_gesture_bubble(s_top_panel, false);
    lv_obj_set_hidden(s_top_panel, true);

    top_panel_config_create(s_top_panel, top_panel_connect_requested);

    /* The SVG-style tab is a sibling of the animated panel so it remains
     * visible and clickable while the drawer is tucked above the screen. */
    s_pull_tab = ui_pull_tab_create(top_layer);
    if (s_pull_tab == NULL) {
        lv_obj_del(s_top_panel);
        s_top_panel = NULL;
        return;
    }
    lv_obj_set_pos(s_pull_tab,
                   (display_width - PULL_TAB_WIDTH) / 2,
                   s_panel_closed_y + s_panel_height - PULL_TAB_BOTTOM_OVERHANG);
    lv_obj_set_hidden(s_pull_tab, true);
    lv_obj_add_event_cb(s_pull_tab, panel_handle_pressed_event_cb,
                        LV_EVENT_PRESSED, NULL);

    /* Use the status-bar's center tab while the drawer is closed; its own
     * bottom-edge tab takes over only while the drawer is expanded. */
    s_status_bar = status_bar_get_root();
    s_status_pull_tab = status_bar_get_pull_tab();
    if (s_status_pull_tab != NULL) {
        lv_obj_add_event_cb(s_status_pull_tab, panel_handle_pressed_event_cb,
                            LV_EVENT_PRESSED, NULL);
        lv_obj_set_hidden(s_status_pull_tab, false);
    } else {
        lv_obj_set_hidden(s_pull_tab, false);
    }

    lv_obj_add_event_cb(s_top_panel, top_panel_gesture_event_cb,
                        LV_EVENT_GESTURE, NULL);

    create_top_swipe_zones(screen_root, display_width);
}
