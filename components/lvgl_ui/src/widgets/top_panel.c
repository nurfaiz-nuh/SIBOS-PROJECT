#include "widgets/top_panel.h"
#include "widgets/insert_wifi.h"
#include "widgets/status_bar.h"
#include "widgets/ui_components.h"
#include "widgets/ui_theme.h"
#include "wifi_manager.h"

#include <stdint.h>
#include <stdio.h>

#define TOP_PANEL_HEIGHT      200
#define PULL_UP_THRESHOLD     (-40)
#define DRAG_TRIGGER_ZONE_Y   40
#define TOP_PULL_ZONE_Y       25

#define SETTINGS_CARD_MARGIN  16
#define SETTINGS_CARD_GAP     8
#define SETTINGS_CARD_Y       151
#define SETTINGS_CARD_HEIGHT  43
#define SETTINGS_SWITCH_W     40
#define SETTINGS_SWITCH_H     22

static lv_obj_t *ui_top_panel = NULL;
static lv_obj_t *s_theme_switch = NULL;
static lv_obj_t *s_theme_mode_label = NULL;
static bool s_strip_press_started = false;
static lv_timer_t *s_wifi_status_timer = NULL;

/* Submit credentials from the form; network events are consumed by the timer. */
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
}

/* Runs in the LVGL timer context, never in the ESP-IDF Wi-Fi event task. */
static void top_panel_wifi_status_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    wifi_manager_status_t status = {0};
    if (wifi_manager_get_status(&status) != ESP_OK) {
        simple_ui_set_wifi_status("Wi-Fi status is unavailable.",
                                  SIMPLE_UI_WIFI_ERROR);
        status_bar_set_wifi_state(false, false);
        return;
    }

    const char *message = wifi_manager_status_message(&status);
    char connected_message[WIFI_MANAGER_IP_TEXT_LEN + 32];

    switch (status.state) {
    case WIFI_MANAGER_STATE_CONNECTED:
        if (status.ip_address[0] != '\0') {
            (void)snprintf(connected_message, sizeof(connected_message),
                           "Connected. IP: %s", status.ip_address);
            message = connected_message;
        }
        simple_ui_set_wifi_status(message, SIMPLE_UI_WIFI_CONNECTED);
        status_bar_set_wifi_state(true, false);
        break;

    case WIFI_MANAGER_STATE_CONNECTING:
    case WIFI_MANAGER_STATE_OBTAINING_IP:
        simple_ui_set_wifi_status(message, SIMPLE_UI_WIFI_BUSY);
        status_bar_set_wifi_state(false, true);
        break;

    case WIFI_MANAGER_STATE_FAILED:
    case WIFI_MANAGER_STATE_DISABLED:
        simple_ui_set_wifi_status(message, SIMPLE_UI_WIFI_ERROR);
        status_bar_set_wifi_state(false, false);
        break;

    case WIFI_MANAGER_STATE_UNINITIALIZED:
    case WIFI_MANAGER_STATE_DISCONNECTED:
    default:
        simple_ui_set_wifi_status(message, SIMPLE_UI_WIFI_IDLE);
        status_bar_set_wifi_state(false, false);
        break;
    }
}

/* Animation callback to set the Y position. */
static void set_obj_y_anim_cb(void *obj, int32_t value)
{
    lv_obj_set_y((lv_obj_t *)obj, value);
}

/* Callback to hide the panel after sliding up. */
static void top_panel_anim_completed_cb(lv_anim_t *animation)
{
    lv_obj_t *panel = (lv_obj_t *)animation->var;
    bool hide_on_finish = (bool)(intptr_t)animation->user_data;

    if (hide_on_finish) {
        lv_obj_set_hidden(panel, true);
    }
}

/* Animate the panel vertically. */
static void animate_top_panel_to_y(lv_obj_t *panel_obj, int32_t target_y, bool hide_on_finish)
{
    if (panel_obj == NULL) return;

    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, panel_obj);
    lv_anim_set_exec_cb(&animation, set_obj_y_anim_cb);
    lv_anim_set_values(&animation, lv_obj_get_y(panel_obj), target_y);
    lv_anim_set_duration(&animation, 300);
    lv_anim_set_completed_cb(&animation, top_panel_anim_completed_cb);
    lv_anim_set_user_data(&animation, (void *)(intptr_t)hide_on_finish);
    lv_anim_start(&animation);
}

/* Retract and hide the top panel. */
static void hide_top_panel(void)
{
    if (ui_top_panel != NULL) {
        animate_top_panel_to_y(ui_top_panel, -TOP_PANEL_HEIGHT, true);
    }
}

/* Tracks cumulative vertical drag on the panel itself. */
static void panel_drag_event_cb(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    lv_obj_t *panel = lv_event_get_current_target_obj(event);

    if (code == LV_EVENT_PRESSING) {
        lv_indev_t *indev = lv_indev_active();
        if (indev == NULL) return;

        lv_point_t touch_pos;
        lv_indev_get_point(indev, &touch_pos);

        if (touch_pos.y > DRAG_TRIGGER_ZONE_Y) return;

        lv_point_t vector;
        lv_indev_get_vect(indev, &vector);

        if (vector.y < 0) {
            int32_t new_y = lv_obj_get_y(panel) + vector.y;
            if (new_y > 0) new_y = 0;
            lv_obj_set_y(panel, new_y);
        }
    } else if (code == LV_EVENT_RELEASED) {
        int32_t current_y = lv_obj_get_y(panel);

        if (current_y < PULL_UP_THRESHOLD) {
            animate_top_panel_to_y(panel, -TOP_PANEL_HEIGHT, true);
        } else {
            animate_top_panel_to_y(panel, 0, false);
        }
    }
}

/* Gesture callback on the panel to retract via upward swipe. */
static void panel_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_GESTURE) return;

    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) return;

    if (lv_indev_get_gesture_dir(indev) == LV_DIR_TOP) {
        hide_top_panel();
    }
}

/* Apply a theme chosen by the switch in the panel's lower-right corner. */
static void theme_switch_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED) return;

    lv_obj_t *theme_switch = lv_event_get_current_target_obj(event);
    const bool dark = lv_obj_has_state(theme_switch, LV_STATE_CHECKED);

    ui_theme_set_mode(dark ? UI_THEME_MODE_DARK : UI_THEME_MODE_LIGHT);
    status_bar_set_theme(dark);

    if (s_theme_mode_label != NULL) {
        lv_label_set_text(s_theme_mode_label, dark ? "Dark" : "Light");
    }
}

/* Make both switches match: compact track, circular white thumb and equal sizing. */
static void style_settings_switch(lv_obj_t *switch_obj, bool checked_color)
{
    if (switch_obj == NULL) return;

    lv_obj_set_size(switch_obj, SETTINGS_SWITCH_W, SETTINGS_SWITCH_H);
    lv_obj_set_style_bg_opa(switch_obj, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(switch_obj, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(switch_obj, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(switch_obj, lv_color_hex(0x64748B), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(switch_obj, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(switch_obj, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(switch_obj, 0, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(switch_obj, lv_color_hex(0x38BDF8), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(switch_obj, lv_color_hex(0xEEEEEE), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(switch_obj, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(switch_obj, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(switch_obj, -2, LV_PART_KNOB);
    lv_obj_set_style_border_width(switch_obj, 0, LV_PART_KNOB);

    if (!checked_color) {
        lv_obj_set_style_bg_color(switch_obj, lv_color_hex(0x94A3B8), LV_PART_INDICATOR | LV_STATE_CHECKED);
    }
}

/* Create a consistent two-line settings card with the switch at its right edge. */
static lv_obj_t *create_setting_card(lv_obj_t *parent,
                                     int32_t x,
                                     int32_t width,
                                     const char *title,
                                     const char *value,
                                     bool switch_is_checked,
                                     bool switch_disabled)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_size(card, width, SETTINGS_CARD_HEIGHT);
    lv_obj_set_pos(card, x, SETTINGS_CARD_Y);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(card, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(card, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_left(card, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_right(card, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_top(card, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(card, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_column(card, 4, LV_PART_MAIN);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(card, false);

    lv_obj_t *text_column = lv_obj_create(card);
    lv_obj_set_size(text_column, width - SETTINGS_SWITCH_W - 26, 32);
    lv_obj_set_style_bg_opa(text_column, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(text_column, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(text_column, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(text_column, 1, LV_PART_MAIN);
    lv_obj_set_flex_flow(text_column, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(text_column, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(text_column, false);

    lv_obj_t *title_label = lv_label_create(text_column);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_font(title_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(title_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);

    lv_obj_t *value_label = lv_label_create(text_column);
    lv_label_set_text(value_label, value);
    lv_obj_set_style_text_font(value_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(value_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);

    lv_obj_t *switch_obj = lv_switch_create(card);
    style_settings_switch(switch_obj, !switch_disabled);

    if (switch_is_checked) {
        lv_obj_add_state(switch_obj, LV_STATE_CHECKED);
    }
    if (switch_disabled) {
        lv_obj_add_state(switch_obj, LV_STATE_DISABLED);
    }

    if (switch_disabled) {
        lv_obj_set_style_bg_color(switch_obj, lv_color_hex(0x94A3B8), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(switch_obj, LV_OPA_COVER, LV_PART_INDICATOR);
    } else {
        s_theme_mode_label = value_label;
    }

    return switch_obj;
}

/*
 * The language switch is present but disabled. Its value label is ready for
 * a future EN/ID implementation.
 */
static void create_panel_settings(void)
{
    if (ui_top_panel == NULL) return;

    const int32_t panel_width = lv_obj_get_width(ui_top_panel);
    const int32_t card_width = (panel_width - (2 * SETTINGS_CARD_MARGIN) - SETTINGS_CARD_GAP) / 2;
    const int32_t left_x = SETTINGS_CARD_MARGIN;
    const int32_t right_x = left_x + card_width + SETTINGS_CARD_GAP;

    lv_obj_t *language_switch = create_setting_card(ui_top_panel, left_x, card_width, "Language", "EN / ID", false, true);
    lv_obj_set_clickable(language_switch, false);

    s_theme_switch =
        create_setting_card(ui_top_panel, right_x, card_width,
                            "Theme",
                            ui_theme_get_mode() == UI_THEME_MODE_DARK ? "Dark" : "Light",
                            ui_theme_get_mode() == UI_THEME_MODE_DARK,
                            false);

    lv_obj_add_event_cb(s_theme_switch, theme_switch_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

/* Build and display the Wi-Fi/settings panel. */
static void show_top_panel(void)
{
    if (ui_top_panel == NULL) {
        ui_top_panel = lv_obj_create(lv_display_get_layer_top(NULL));
        lv_obj_set_size(ui_top_panel, LV_PCT(100), TOP_PANEL_HEIGHT);
        lv_obj_set_y(ui_top_panel, -TOP_PANEL_HEIGHT);
        lv_obj_set_style_bg_color(ui_top_panel, lv_color_hex(UI_COLOR_PANEL), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(ui_top_panel, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(ui_top_panel, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(ui_top_panel, 0, LV_PART_MAIN);
        /*
         * Child card positions are absolute within the panel. Remove LVGL's
         * default 8 px content padding so their calculated margins are truly
         * symmetric relative to the panel's outer edges.
         */
        lv_obj_set_style_pad_all(ui_top_panel, 0, LV_PART_MAIN);

        lv_obj_set_clickable(ui_top_panel, true);
        lv_obj_set_scrollable(ui_top_panel, false);
        lv_obj_set_gesture_bubble(ui_top_panel, false);

        simple_ui_create(ui_top_panel, top_panel_connect_requested);
        create_panel_settings();

        if (s_wifi_status_timer == NULL) {
            s_wifi_status_timer = lv_timer_create(top_panel_wifi_status_timer_cb, 250, NULL);
        }
        top_panel_wifi_status_timer_cb(s_wifi_status_timer);

        lv_obj_add_event_cb(ui_top_panel, panel_drag_event_cb, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(ui_top_panel, panel_drag_event_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(ui_top_panel, panel_event_cb, LV_EVENT_GESTURE, NULL);
    }

    ui_theme_refresh();
    lv_obj_set_hidden(ui_top_panel, false);
    animate_top_panel_to_y(ui_top_panel, 0, false);
}

static void top_strip_gesture_event_cb(lv_event_t *event)
{
    lv_event_code_t event_code = lv_event_get_code(event);

    if (event_code == LV_EVENT_PRESSED) {
        s_strip_press_started = true;
    } else if (event_code == LV_EVENT_RELEASED ||
               event_code == LV_EVENT_PRESS_LOST) {
        s_strip_press_started = false;
    } else if (event_code == LV_EVENT_GESTURE) {
        if (!s_strip_press_started) return;

        lv_indev_t *indev = lv_indev_active();
        if (indev == NULL) return;

        if (lv_indev_get_gesture_dir(indev) == LV_DIR_BOTTOM) {
            show_top_panel();
        }

        s_strip_press_started = false;
    }
}

void top_panel_init(lv_obj_t *screen_root)
{
    if (screen_root == NULL) return;

    lv_obj_set_press_lock(screen_root, true);

    lv_obj_t *top_strip = lv_obj_create(screen_root);
    lv_obj_set_size(top_strip, LV_PCT(100), TOP_PULL_ZONE_Y);
    lv_obj_set_pos(top_strip, 0, 0);

    lv_obj_set_style_bg_opa(top_strip, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(top_strip, 0, LV_PART_MAIN);

    lv_obj_set_clickable(top_strip, true);
    lv_obj_set_scrollable(top_strip, false);
    lv_obj_set_scroll_chain(top_strip, false);
    lv_obj_set_gesture_bubble(top_strip, false);

    lv_obj_add_event_cb(top_strip, top_strip_gesture_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(top_strip, top_strip_gesture_event_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(top_strip, top_strip_gesture_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(top_strip, top_strip_gesture_event_cb, LV_EVENT_GESTURE, NULL);
}
