#include "widgets/insert_wifi.h"
#include "widgets/ui_components.h"

#include <stdbool.h>
#include <string.h>

/* UI objects */
static lv_obj_t *ssid_textarea;
static lv_obj_t *password_textarea;
static lv_obj_t *keyboard;
static lv_obj_t *password_eye;
static lv_obj_t *connection_arc;
static bool connection_arc_animating;
static lv_obj_t *connection_status_label;

static simple_ui_connect_cb_t s_connect_cb;

/*
 * Desired distance from each text area's right edge to the visual
 * center of its trailing-side icon. Increase to move both icons left;
 * decrease to move both icons right.
 */
#define WIFI_ICON_CENTER_INSET      -25
#define WIFI_PASSWORD_EYE_SIZE       32
#define WIFI_CONNECTION_ARC_SIZE     18

/* Password visibility state */
static bool password_visible;

/* Show the on-screen keyboard for the text area that was selected. */
static void textarea_event_cb(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);

    if (code == LV_EVENT_CLICKED || code == LV_EVENT_FOCUSED) {
        lv_obj_t *textarea = lv_event_get_target_obj(event);
        lv_keyboard_set_textarea(keyboard, textarea);
        lv_obj_set_hidden(keyboard, false);
    }
}

/* Keyboard OK advances from SSID to password, then submits the credentials. */
static void keyboard_event_cb(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);

    if (code == LV_EVENT_CANCEL) {
        lv_keyboard_set_textarea(keyboard, NULL);
        lv_obj_set_hidden(keyboard, true);
        return;
    }

    if (code != LV_EVENT_READY) {
        return;
    }

    lv_obj_t *active_textarea = lv_keyboard_get_textarea(keyboard);

    if (active_textarea == ssid_textarea) {
        lv_keyboard_set_textarea(keyboard, password_textarea);
        lv_textarea_set_cursor_pos(password_textarea, LV_TEXTAREA_CURSOR_LAST);
        lv_obj_set_hidden(keyboard, false);
        return;
    }

    if (active_textarea != password_textarea) {
        lv_keyboard_set_textarea(keyboard, NULL);
        lv_obj_set_hidden(keyboard, true);
        return;
    }

    const char *ssid = lv_textarea_get_text(ssid_textarea);
    const char *password = lv_textarea_get_text(password_textarea);

    lv_keyboard_set_textarea(keyboard, NULL);
    lv_obj_set_hidden(keyboard, true);

    if (ssid == NULL || ssid[0] == '\0') {
        simple_ui_set_wifi_status("Please enter a network name (SSID).",
                                  SIMPLE_UI_WIFI_ERROR);
        return;
    }

    if (s_connect_cb != NULL) {
        simple_ui_set_wifi_status("Submitting Wi-Fi credentials...",
                                  SIMPLE_UI_WIFI_BUSY);
        s_connect_cb(ssid, password != NULL ? password : "");
    } else {
        simple_ui_set_wifi_status("Wi-Fi connection is unavailable.",
                                  SIMPLE_UI_WIFI_ERROR);
    }
}

/* Rotate the SSID-field arc while the station is connecting. */
static void connection_arc_anim_exec_cb(void *var, int32_t rotation)
{
    lv_arc_set_rotation((lv_obj_t *)var, rotation);
}

/* Toggle password visibility without changing the entered value. */
static void password_eye_event_cb(lv_event_t *event)
{
    (void)event;

    password_visible = !password_visible;
    lv_textarea_set_password_mode(password_textarea, !password_visible);
    lv_textarea_set_placeholder_text(password_textarea, "Enter password");

    lv_label_set_text(lv_obj_get_child(password_eye, 0),
                      password_visible ? LV_SYMBOL_EYE_OPEN : LV_SYMBOL_EYE_CLOSE);
}

void simple_ui_create(lv_obj_t *parent, simple_ui_connect_cb_t connect_cb)
{
    if (parent == NULL) {
        parent = lv_screen_active();
    }
    if (parent == NULL) {
        return;
    }

    s_connect_cb = connect_cb;
    password_visible = false;

    lv_obj_t *title = lv_label_create(parent);
    lv_label_set_text(title, "Wi-Fi STA Configuration");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 16, 3);

    lv_obj_t *ssid_label = lv_label_create(parent);
    lv_label_set_text(ssid_label, "Network name (SSID)");
    lv_obj_set_style_text_font(ssid_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(ssid_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(ssid_label, LV_ALIGN_TOP_LEFT, 16, 20);

    ssid_textarea = lv_textarea_create(parent);
    lv_obj_set_size(ssid_textarea, lv_pct(88), 35);
    lv_obj_set_style_pad_right(ssid_textarea, 40, LV_PART_MAIN);
    lv_obj_align(ssid_textarea, LV_ALIGN_TOP_MID, 0, 33);
    lv_textarea_set_one_line(ssid_textarea, true);
    lv_textarea_set_max_length(ssid_textarea, 32);
    lv_textarea_set_placeholder_text(ssid_textarea, "Enter Wi-Fi SSID");
    lv_obj_add_event_cb(ssid_textarea, textarea_event_cb, LV_EVENT_ALL, NULL);

    lv_obj_t *password_label = lv_label_create(parent);
    lv_label_set_text(password_label, "Password");
    lv_obj_set_style_text_font(password_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(password_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(password_label, LV_ALIGN_TOP_LEFT, 16, 72);

    password_textarea = lv_textarea_create(parent);
    lv_obj_set_size(password_textarea, lv_pct(88), 35);
    lv_obj_set_style_pad_right(password_textarea, 40, LV_PART_MAIN);
    lv_obj_align(password_textarea, LV_ALIGN_TOP_MID, 0, 85);
    lv_textarea_set_one_line(password_textarea, true);
    lv_textarea_set_max_length(password_textarea, 64);
    lv_textarea_set_placeholder_text(password_textarea, "Enter password");
    lv_textarea_set_password_mode(password_textarea, true);
    lv_textarea_set_password_show_time(password_textarea, 1500);
    lv_obj_add_event_cb(password_textarea, textarea_event_cb, LV_EVENT_ALL, NULL);

    password_eye = lv_button_create(parent);
    lv_obj_set_size(password_eye, WIFI_PASSWORD_EYE_SIZE, WIFI_PASSWORD_EYE_SIZE);
    lv_obj_set_style_pad_all(password_eye, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(password_eye, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(password_eye, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(password_eye, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_align_to(password_eye, password_textarea, LV_ALIGN_RIGHT_MID,
                    (WIFI_PASSWORD_EYE_SIZE / 2) - WIFI_ICON_CENTER_INSET, 0);
    lv_obj_add_event_cb(password_eye, password_eye_event_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *eye_label = lv_label_create(password_eye);
    lv_label_set_text(eye_label, LV_SYMBOL_EYE_CLOSE);
    lv_obj_set_style_text_font(eye_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(eye_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_center(eye_label);

    connection_arc = lv_arc_create(parent);
    lv_obj_set_size(connection_arc, WIFI_CONNECTION_ARC_SIZE, WIFI_CONNECTION_ARC_SIZE);
    lv_arc_set_mode(connection_arc, LV_ARC_MODE_NORMAL);
    lv_arc_set_bg_angles(connection_arc, 0, 360);
    lv_arc_set_angles(connection_arc, 0, 90);
    lv_arc_set_rotation(connection_arc, 0);
    lv_obj_set_style_arc_width(connection_arc, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(connection_arc, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_arc_width(connection_arc, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(connection_arc, lv_color_hex(UI_COLOR_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(connection_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(connection_arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_border_opa(connection_arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_clickable(connection_arc, false);
    /* Align the arc's center to the same inset as the password eye. */
    lv_obj_align_to(connection_arc, ssid_textarea, LV_ALIGN_RIGHT_MID,
                    (WIFI_CONNECTION_ARC_SIZE / 2) - WIFI_ICON_CENTER_INSET, 0);
    lv_obj_set_hidden(connection_arc, true);

    connection_status_label = lv_label_create(parent);
    lv_obj_set_width(connection_status_label, lv_pct(90));
    lv_label_set_long_mode(connection_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(connection_status_label, "Enter Wi-Fi credentials to connect.");
    lv_obj_set_style_text_font(connection_status_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(connection_status_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(connection_status_label, LV_ALIGN_TOP_LEFT, 16, 126);

    keyboard = lv_keyboard_create(lv_display_get_layer_top(NULL));
    lv_obj_set_size(keyboard, lv_pct(100), lv_pct(50));
    lv_obj_align(keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_hidden(keyboard, true);
    lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(keyboard, true);
    lv_obj_add_event_cb(keyboard, keyboard_event_cb, LV_EVENT_ALL, NULL);
}

void simple_ui_set_wifi_status(const char *message, simple_ui_wifi_status_t status)
{
    if (connection_status_label == NULL || connection_arc == NULL) {
        return;
    }

    const char *text = (message != NULL) ? message : "";
    if (strcmp(lv_label_get_text(connection_status_label), text) != 0) {
        lv_label_set_text(connection_status_label, text);
    }

    uint32_t color = UI_COLOR_MUTED;
    switch (status) {
    case SIMPLE_UI_WIFI_BUSY:
        color = UI_COLOR_ACCENT;
        break;
    case SIMPLE_UI_WIFI_CONNECTED:
        color = 0x00FF00;
        break;
    case SIMPLE_UI_WIFI_ERROR:
        color = 0xFF0000;
        break;
    case SIMPLE_UI_WIFI_IDLE:
    default:
        color = UI_COLOR_MUTED;
        break;
    }

    lv_obj_set_style_text_color(connection_status_label, lv_color_hex(color), LV_PART_MAIN);

    const bool busy = (status == SIMPLE_UI_WIFI_BUSY);
    if (busy && !connection_arc_animating) {
        lv_anim_t animation;
        lv_anim_init(&animation);
        lv_anim_set_var(&animation, connection_arc);
        lv_anim_set_exec_cb(&animation, connection_arc_anim_exec_cb);
        lv_anim_set_values(&animation, 0, 360);
        lv_anim_set_duration(&animation, 1000);
        lv_anim_set_repeat_count(&animation, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_path_cb(&animation, lv_anim_path_linear);
        lv_anim_start(&animation);
        connection_arc_animating = true;
    } else if (!busy && connection_arc_animating) {
        lv_anim_delete(connection_arc, connection_arc_anim_exec_cb);
        lv_arc_set_rotation(connection_arc, 0);
        connection_arc_animating = false;
    }
    lv_obj_set_hidden(connection_arc, !busy);
}

lv_obj_t *simple_ui_get_textarea(void)
{
    return ssid_textarea;
}

lv_obj_t *simple_ui_get_password_textarea(void)
{
    return password_textarea;
}
