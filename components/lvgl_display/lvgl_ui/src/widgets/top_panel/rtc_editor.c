#include "widgets/top_panel/rtc_editor.h"
#include "widgets/ui_fonts.h"

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sdkconfig.h"
#include "device_data.h"
#include "device_monitor.h"
#include "wifi_manager.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_language.h"
#include "widgets/ui_time_format.h"
#include "widgets/ui_components.h"

#define RTC_CARD_Y              55
#define RTC_CARD_HEIGHT         90
#define RTC_DATE_DIALOG_W       304
#define RTC_DATE_DIALOG_H       224
#define RTC_DATE_CALENDAR_W     286
#define RTC_DATE_CALENDAR_H     154
#define RTC_TIME_DIALOG_W       304
#define RTC_TIME_DIALOG_H       220

/* DATE & TIME page network-time button layout (pixels). */
#define RTC_NETWORK_TIME_BUTTON_X       60
#define RTC_NETWORK_TIME_BUTTON_Y       170
#define RTC_NETWORK_TIME_BUTTON_WIDTH   150
#define RTC_NETWORK_TIME_BUTTON_HEIGHT  24
/* Distance from the right edge of the DATE & TIME page, in pixels. */
#define RTC_NETWORK_TIME_BUTTON_RIGHT_MARGIN  8

static lv_obj_t *s_page;
static lv_obj_t *s_date_value_label;
static lv_obj_t *s_time_value_label;
static lv_obj_t *s_overview_status_label;

static lv_obj_t *s_modal_overlay;
static lv_obj_t *s_modal_status_label;
static lv_obj_t *s_calendar;
static lv_obj_t *s_date_tabs[3];
static lv_obj_t *s_date_year_view;
static lv_obj_t *s_date_month_view;
static lv_obj_t *s_year_range_label;
static lv_obj_t *s_year_buttons[12];
static lv_obj_t *s_hour_roller;
static lv_obj_t *s_minute_roller;
static lv_obj_t *s_second_roller;
static lv_obj_t *s_time_format_button;
static lv_obj_t *s_ampm_button;
static lv_obj_t *s_network_time_button;
static lv_obj_t *s_network_time_button_label;

static lv_calendar_date_t s_selected_date;
static rtc_editor_back_cb_t s_back_cb;
static void *s_back_user_data;
static rtc_editor_network_time_cb_t s_network_time_callback;
static void *s_network_time_callback_user_data;
static rtc_editor_time_format_cb_t s_time_format_callback;
static void *s_time_format_callback_user_data;
static struct tm s_initial_time;
static bool s_time_is_pm;
static bool s_date_day_was_selected;
static int32_t s_year_page_start;

static void rtc_editor_date_update_selected_label(void);
static void rtc_editor_date_update_tabs(void);
static void rtc_editor_refresh_network_time_button(void);

static void rtc_editor_style_button(lv_obj_t *button)
{
    lv_obj_set_style_radius(button, 6, LV_PART_MAIN);
    lv_obj_set_style_bg_color(button, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(button, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(button, 4, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(button, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_shadow_offset_y(button, 2, LV_PART_MAIN);
    lv_obj_set_style_text_color(button, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_pad_all(button, 2, LV_PART_MAIN);
}

void rtc_editor_set_network_time_callback(
    rtc_editor_network_time_cb_t callback,
    void *user_data)
{
    s_network_time_callback = callback;
    s_network_time_callback_user_data = user_data;
}

void rtc_editor_set_time_format_callback(
    rtc_editor_time_format_cb_t callback,
    void *user_data)
{
    s_time_format_callback = callback;
    s_time_format_callback_user_data = user_data;
}

static void rtc_editor_network_time_button_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED &&
        s_network_time_callback != NULL) {
        s_network_time_callback(s_network_time_callback_user_data);
    }
}

static void rtc_editor_refresh_network_time_button(void)
{
    if (s_network_time_button_label == NULL) {
        return;
    }

    bool enabled = false;
    const esp_err_t error = wifi_manager_get_network_time_enabled(&enabled);
    const char *label = error == ESP_OK
                            ? (enabled ? "USE NETWORK TIME: TRUE"
                                       : "USE NETWORK TIME: FALSE")
                            : "USE NETWORK TIME: N/A";
    /* Keep unavailable status muted; otherwise match the Wi-Fi page button. */
    lv_label_set_text(s_network_time_button_label, label);
    lv_obj_set_style_text_color(
        s_network_time_button_label,
        ui_theme_get_color(error == ESP_OK ? UI_THEME_COLOR_TEXT
                                           : UI_THEME_COLOR_MUTED),
        LV_PART_MAIN);
}

static void rtc_editor_set_status(const char *message, bool error)
{
    const lv_color_t color = error ? lv_color_hex(UI_COLOR_RED) : ui_theme_get_color(UI_THEME_COLOR_GREEN);

    if (s_overview_status_label != NULL) {
        lv_label_set_text(s_overview_status_label, message != NULL ? message : "");
        lv_obj_set_style_text_color(s_overview_status_label, color, LV_PART_MAIN);
    }

    if (s_modal_status_label != NULL) {
        lv_label_set_text(s_modal_status_label, message != NULL ? message : "");
        lv_obj_set_style_text_color(s_modal_status_label, color, LV_PART_MAIN);
    }
}

esp_err_t rtc_editor_get_current_time(struct tm *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    device_data_snapshot_t snapshot = {0};
    esp_err_t error = device_data_get_snapshot(&snapshot, 0);
    if (error != ESP_OK) {
        return error;
    }
    if (!snapshot.rtc_time_valid) {
        return snapshot.rtc_last_error != ESP_OK
                   ? snapshot.rtc_last_error
                   : ESP_ERR_NOT_FOUND;
    }

    *out = snapshot.date_time;
    return ESP_OK;
}

static void rtc_editor_update_summary(const struct tm *value)
{
    if (value == NULL) {
        return;
    }

    if (s_date_value_label != NULL) {
        char date_text[24];
        (void)strftime(date_text, sizeof(date_text), "%d %b %Y", value);
        lv_label_set_text(s_date_value_label, date_text);
    }

    if (s_time_value_label != NULL) {
        char time_text[16];
        if (ui_time_format_format(time_text, sizeof(time_text), value, true)) {
            lv_label_set_text(s_time_value_label, time_text);
        }
    }
}

static void rtc_editor_seed_fallback_time(void)
{
    time_t epoch = time(NULL);
    if (epoch >= (time_t)946684800 &&
        localtime_r(&epoch, &s_initial_time) != NULL &&
        s_initial_time.tm_year >= 100 && s_initial_time.tm_year <= 199) {
        return;
    }

    memset(&s_initial_time, 0, sizeof(s_initial_time));
    s_initial_time.tm_year = 100;
    s_initial_time.tm_mon = 0;
    s_initial_time.tm_mday = 1;
    s_initial_time.tm_isdst = 0;
}

static void rtc_editor_update_calendar_selection(void)
{
#if LV_USE_CALENDAR
    if (s_calendar == NULL) {
        return;
    }

    lv_calendar_set_today_date(s_calendar,
                               s_selected_date.year,
                               s_selected_date.month,
                               s_selected_date.day);
    lv_calendar_set_month_shown(s_calendar,
                                s_selected_date.year,
                                s_selected_date.month);
    lv_calendar_set_highlighted_dates(s_calendar, &s_selected_date, 1);
#endif
}

static int32_t rtc_editor_hour_to_12h(int32_t hour24)
{
    const int32_t hour12 = hour24 % 12;
    return hour12 == 0 ? 12 : hour12;
}

static void rtc_editor_set_roller_options(lv_obj_t *roller,
                                            int32_t minimum,
                                            int32_t maximum,
                                            int32_t value)
{
    if (roller == NULL || minimum > maximum) {
        return;
    }

    char options[192];
    size_t used = 0;
    for (int32_t number = minimum; number <= maximum; ++number) {
        const int written = snprintf(options + used, sizeof(options) - used,
                                     number == maximum ? "%02ld" : "%02ld\n",
                                     (long)number);
        if (written < 0 || (size_t)written >= sizeof(options) - used) {
            return;
        }
        used += (size_t)written;
    }

    lv_roller_set_options(roller, options, LV_ROLLER_MODE_NORMAL);
    const int32_t selected = value - minimum;
    lv_roller_set_selected(roller,
                           (uint32_t)(selected < 0 ? 0 : selected),
                           LV_ANIM_OFF);
}

static int32_t rtc_editor_get_hour_24h_from_controls(void)
{
    if (s_hour_roller == NULL) {
        return s_initial_time.tm_hour;
    }

    const int32_t selected = (int32_t)lv_roller_get_selected(s_hour_roller);
    const int32_t hour = ui_time_format_is_24_hour() ? selected : selected + 1;
    if (ui_time_format_is_24_hour()) {
        return hour;
    }

    return (hour % 12) + (s_time_is_pm ? 12 : 0);
}

static void rtc_editor_update_time_controls(int32_t hour24, int32_t minute, int32_t second)
{
    s_time_is_pm = hour24 >= 12;

    if (s_hour_roller != NULL) {
        const int32_t displayed_hour =
            ui_time_format_is_24_hour() ? hour24 : rtc_editor_hour_to_12h(hour24);
        rtc_editor_set_roller_options(s_hour_roller,
                                      ui_time_format_is_24_hour() ? 0 : 1,
                                      ui_time_format_is_24_hour() ? 23 : 12,
                                      displayed_hour);
    }
    if (s_minute_roller != NULL) {
        lv_roller_set_selected(s_minute_roller, (uint32_t)minute, LV_ANIM_OFF);
    }
    if (s_second_roller != NULL) {
        lv_roller_set_selected(s_second_roller, (uint32_t)second, LV_ANIM_OFF);
    }

    if (s_ampm_button != NULL) {
        lv_label_set_text(lv_obj_get_child(s_ampm_button, 0),
                          s_time_is_pm ? "PM" : "AM");
        lv_obj_set_hidden(s_ampm_button, ui_time_format_is_24_hour());
    }
    if (s_time_format_button != NULL) {
        lv_label_set_text(lv_obj_get_child(s_time_format_button, 0),
                          ui_time_format_is_24_hour() ? "24-HOUR" : "12-HOUR");
    }
}

void rtc_editor_refresh(void)
{
    if (s_page == NULL || s_modal_overlay != NULL) {
        return;
    }

    rtc_editor_refresh_network_time_button();

    struct tm current = {0};
    esp_err_t error = rtc_editor_get_current_time(&current);
    if (error != ESP_OK) {
        if (s_date_value_label != NULL) {
            lv_label_set_text(s_date_value_label, "Unavailable");
        }
        if (s_time_value_label != NULL) {
            lv_label_set_text(s_time_value_label, "--:--:--");
        }
        if (s_overview_status_label != NULL) {
            lv_label_set_text(s_overview_status_label,
                              "RTC NOT READY.\nCHECK DS3231.");
            lv_obj_set_style_text_color(s_overview_status_label,
                                        lv_color_hex(UI_COLOR_RED), LV_PART_MAIN);
        }
        return;
    }

    s_initial_time = current;
    s_selected_date.year = (uint16_t)(current.tm_year + 1900);
    s_selected_date.month = (uint8_t)(current.tm_mon + 1);
    s_selected_date.day = (uint8_t)current.tm_mday;
    rtc_editor_update_summary(&current);

    if (s_overview_status_label != NULL) {
        lv_label_set_text(s_overview_status_label, "DS3231 DATE AND TIME");
        lv_obj_set_style_text_color(s_overview_status_label,
                                    ui_theme_get_color(UI_THEME_COLOR_GREEN), LV_PART_MAIN);
    }
}

static void rtc_editor_close_modal(void)
{
    if (s_modal_overlay != NULL) {
        lv_obj_t *overlay = s_modal_overlay;
        s_modal_overlay = NULL;
        lv_obj_del(overlay);
    }

    s_modal_status_label = NULL;
    s_calendar = NULL;
    s_date_tabs[0] = NULL;
    s_date_tabs[1] = NULL;
    s_date_tabs[2] = NULL;
    s_date_year_view = NULL;
    s_date_month_view = NULL;
    s_year_range_label = NULL;
    memset(s_year_buttons, 0, sizeof(s_year_buttons));
    s_date_day_was_selected = false;
    s_hour_roller = NULL;
    s_minute_roller = NULL;
    s_second_roller = NULL;
    s_time_format_button = NULL;
    s_ampm_button = NULL;
}

void rtc_editor_close_window(void)
{
    rtc_editor_close_modal();
}

static lv_obj_t *rtc_editor_create_modal_overlay(lv_coord_t dialog_width,
                                                  lv_coord_t dialog_height)
{
    lv_display_t *display = lv_display_get_default();
    if (display == NULL) {
        return NULL;
    }

    lv_obj_t *top_layer = lv_display_get_layer_top(display);
    s_modal_overlay = lv_obj_create(top_layer);
    lv_obj_set_size(s_modal_overlay,
                    lv_display_get_horizontal_resolution(display),
                    lv_display_get_vertical_resolution(display));
    lv_obj_set_pos(s_modal_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_modal_overlay, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_modal_overlay, LV_OPA_50, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_modal_overlay, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(s_modal_overlay, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_modal_overlay, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(s_modal_overlay, false);
    lv_obj_set_clickable(s_modal_overlay, true);

    lv_obj_t *dialog = lv_obj_create(s_modal_overlay);
    lv_obj_set_size(dialog, dialog_width, dialog_height);
    lv_obj_center(dialog);
    lv_obj_set_style_bg_color(dialog, ui_theme_get_color(UI_THEME_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(dialog, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(dialog, ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_border_width(dialog, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(dialog, 10, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(dialog, 12, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(dialog, LV_OPA_40, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dialog, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(dialog, false);
    lv_obj_set_clickable(dialog, true);

    return dialog;
}

static void rtc_editor_overlay_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED &&
        lv_event_get_target_obj(event) == s_modal_overlay) {
        rtc_editor_close_modal();
    }
}

static void rtc_editor_modal_cancel_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        rtc_editor_close_modal();
    }
}

static void rtc_editor_back_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED && s_back_cb != NULL) {
        rtc_editor_close_modal();
        s_back_cb(s_back_user_data);
    }
}

static void rtc_editor_calendar_event_cb(lv_event_t *event)
{
#if LV_USE_CALENDAR
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED || s_calendar == NULL) {
        return;
    }

    lv_calendar_date_t selected = {0};
    if (lv_calendar_get_pressed_date(s_calendar, &selected) == LV_RESULT_OK) {
        s_selected_date = selected;
        s_date_day_was_selected = true;
        lv_calendar_set_highlighted_dates(s_calendar, &s_selected_date, 1);
        rtc_editor_date_update_tabs();
    }
#else
    (void)event;
#endif
}

static lv_obj_t *rtc_editor_create_roller(lv_obj_t *parent,
                                             int32_t x,
                                             int32_t y,
                                             int32_t minimum,
                                             int32_t maximum,
                                             int32_t value)
{
    lv_obj_t *roller = lv_roller_create(parent);
    lv_obj_set_size(roller, 88, 112);
    lv_obj_set_pos(roller, x, y);
    lv_roller_set_visible_row_count(roller, 5);
    /* Keep the five-row wheel tall enough for comfortable touch scrolling. */
    lv_obj_set_height(roller, 112);
    lv_obj_set_style_text_font(roller, UI_FONT_MEDIUM(14), LV_PART_MAIN);
    lv_obj_set_style_text_color(roller, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(roller, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(roller, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(roller, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(roller, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(roller, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(roller, 6, LV_PART_MAIN);
    const ui_theme_color_t selected_color =
        ui_theme_get_mode() == UI_THEME_MODE_LIGHT
            ? UI_THEME_COLOR_BORDER : UI_THEME_COLOR_PANEL;
    lv_obj_set_style_bg_color(roller, ui_theme_get_color(selected_color), LV_PART_SELECTED);
    lv_obj_set_style_bg_opa(roller, LV_OPA_COVER, LV_PART_SELECTED);
    lv_obj_set_style_text_color(roller, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_SELECTED);
    lv_obj_set_style_text_font(roller, UI_FONT_MEDIUM(16), LV_PART_SELECTED);
    lv_obj_set_style_border_width(roller, 0, LV_PART_SELECTED);
    lv_obj_set_scroll_dir(roller, LV_DIR_VER);
    rtc_editor_set_roller_options(roller, minimum, maximum, value);
    return roller;
}

static void rtc_editor_show_popup_status(const char *message, bool error)
{
    if (s_modal_status_label == NULL) {
        return;
    }

    lv_label_set_text(s_modal_status_label, message != NULL ? message : "");
    lv_obj_set_style_text_color(s_modal_status_label,
                                lv_color_hex(error ? UI_COLOR_RED : UI_COLOR_MUTED),
                                LV_PART_MAIN);
}

static void rtc_editor_date_save_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    if (s_calendar != NULL && s_date_day_was_selected) {
        lv_calendar_date_t pressed = {0};
        if (lv_calendar_get_pressed_date(s_calendar, &pressed) == LV_RESULT_OK) {
            s_selected_date = pressed;
        }
    }

    struct tm target = s_initial_time;
    target.tm_year = (int)s_selected_date.year - 1900;
    target.tm_mon = (int)s_selected_date.month - 1;
    target.tm_mday = (int)s_selected_date.day;
    target.tm_wday = -1;

    esp_err_t error = device_monitor_request_rtc_set_time(&target);
    if (error == ESP_OK) {
        s_initial_time = target;
        rtc_editor_update_summary(&target);
        rtc_editor_set_status("DATE UPDATE QUEUED", false);
        rtc_editor_close_modal();
    } else {
        char message[64];
        (void)snprintf(message, sizeof(message), "SAVE FAILED: %s",
                       esp_err_to_name(error));
        rtc_editor_show_popup_status(message, true);
    }
}

static void rtc_editor_time_format_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    const int32_t hour24 = rtc_editor_get_hour_24h_from_controls();
    ui_time_format_set_24_hour(!ui_time_format_is_24_hour());
    rtc_editor_update_time_controls(hour24,
                                    (int32_t)lv_roller_get_selected(s_minute_roller),
                                    (int32_t)lv_roller_get_selected(s_second_roller));
    rtc_editor_update_summary(&s_initial_time);
    rtc_editor_show_popup_status(ui_time_format_is_24_hour() ? "24-HOUR TIME" : "12-HOUR TIME",
                                 false);
    if (s_time_format_callback != NULL) {
        s_time_format_callback(s_time_format_callback_user_data);
    }
}

static void rtc_editor_ampm_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED || ui_time_format_is_24_hour()) {
        return;
    }

    s_time_is_pm = !s_time_is_pm;
    lv_label_set_text(lv_obj_get_child(s_ampm_button, 0),
                      s_time_is_pm ? "PM" : "AM");
}

static void rtc_editor_time_save_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    struct tm target = s_initial_time;
    target.tm_hour = rtc_editor_get_hour_24h_from_controls();
    target.tm_min = (int)lv_roller_get_selected(s_minute_roller);
    target.tm_sec = (int)lv_roller_get_selected(s_second_roller);

    esp_err_t error = device_monitor_request_rtc_set_time(&target);
    if (error == ESP_OK) {
        s_initial_time = target;
        rtc_editor_update_summary(&target);
        rtc_editor_set_status("TIME UPDATE QUEUED", false);
        rtc_editor_close_modal();
    } else {
        char message[64];
        (void)snprintf(message, sizeof(message), "SAVE FAILED: %s",
                       esp_err_to_name(error));
        rtc_editor_show_popup_status(message, true);
    }
}

static lv_obj_t *rtc_editor_create_header_label(lv_obj_t *parent, const char *text)
{
    lv_obj_t *title = lv_label_create(parent);
    lv_label_set_text(title, ui_language_translate_text(text));
    lv_obj_set_style_text_font(title, UI_FONT_SEMIBOLD(12), LV_PART_MAIN);
    lv_obj_set_style_text_color(title, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);
    return title;
}

static lv_obj_t *rtc_editor_create_action_button(lv_obj_t *parent,
                                                  int32_t x,
                                                  int32_t y,
                                                  int32_t width,
                                                  const char *text,
                                                  lv_event_cb_t callback,
                                                  uint32_t semantic_color)
{
    lv_obj_t *button = ui_button_create_cancelable(parent);
    if (button == NULL) return NULL;

    lv_obj_set_size(button, width, 24);
    lv_obj_set_pos(button, x, y);
    if (semantic_color != 0U) {
        ui_button_set_semantic_color(button, semantic_color);
    } else {
        rtc_editor_style_button(button);
    }

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_center(label);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);
    return button;
}


typedef enum {
    RTC_DATE_VIEW_YEAR = 0,
    RTC_DATE_VIEW_MONTH,
    RTC_DATE_VIEW_DAY,
} rtc_date_view_t;

static const char *s_month_names[12] = {
    "JANUARY", "FEBRUARY", "MARCH", "APRIL",
    "MAY", "JUNE", "JULY", "AUGUST",
    "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"
};

static const char *s_month_abbreviations[12] = {
    "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
};

static const char *s_month_abbreviations_indonesian[12] = {
    "JAN", "FEB", "MAR", "APR", "MEI", "JUN",
    "JUL", "AGU", "SEP", "OKT", "NOV", "DES"
};

static uint8_t rtc_editor_days_in_month(uint16_t year, uint8_t month)
{
    static const uint8_t month_days[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };

    if (month < 1 || month > 12) {
        return 31;
    }
    if (month != 2) {
        return month_days[month - 1];
    }

    const bool leap_year = ((year % 4U) == 0U && (year % 100U) != 0U) ||
                           ((year % 400U) == 0U);
    return leap_year ? 29 : 28;
}

static void rtc_editor_clamp_selected_day(void)
{
    const uint8_t last_day =
        rtc_editor_days_in_month(s_selected_date.year, s_selected_date.month);
    if (s_selected_date.day > last_day) {
        s_selected_date.day = last_day;
    }
}

static lv_obj_t *rtc_editor_create_date_picker_view(lv_obj_t *parent)
{
    lv_obj_t *view = lv_obj_create(parent);
    lv_obj_set_size(view, RTC_DATE_CALENDAR_W, RTC_DATE_CALENDAR_H);
    lv_obj_set_pos(view, 9, 34);
    lv_obj_set_style_bg_color(view, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(view, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(view, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(view, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(view, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(view, 4, LV_PART_MAIN);
    lv_obj_set_scrollable(view, false);
    return view;
}

static void rtc_editor_date_update_selected_label(void)
{
    if (s_modal_status_label == NULL) {
        return;
    }

    char selected_text[32];
    const char *month_abbreviation =
        ui_language_get() == UI_LANGUAGE_INDONESIAN
            ? s_month_abbreviations_indonesian[s_selected_date.month - 1]
            : s_month_abbreviations[s_selected_date.month - 1];
    (void)snprintf(selected_text, sizeof(selected_text),
                   "SELECTED: %02u-%s-%04u",
                   (unsigned)s_selected_date.day, month_abbreviation,
                   (unsigned)s_selected_date.year);
    lv_label_set_text(s_modal_status_label, selected_text);
}

static void rtc_editor_date_update_tabs(void)
{
    if (s_date_tabs[0] == NULL) {
        return;
    }

    char labels[3][24];
    (void)snprintf(labels[RTC_DATE_VIEW_YEAR], sizeof(labels[0]), "YEAR: %u",
                   (unsigned)s_selected_date.year);
    const char *month_abbreviation =
        ui_language_get() == UI_LANGUAGE_INDONESIAN
            ? s_month_abbreviations_indonesian[s_selected_date.month - 1]
            : s_month_abbreviations[s_selected_date.month - 1];
    (void)snprintf(labels[RTC_DATE_VIEW_MONTH], sizeof(labels[1]), "MONTH: %s",
                   month_abbreviation);
    (void)snprintf(labels[RTC_DATE_VIEW_DAY], sizeof(labels[2]), "DAY: %u",
                   (unsigned)s_selected_date.day);

    for (int i = 0; i < 3; ++i) {
        lv_obj_t *label = lv_obj_get_child(s_date_tabs[i], 0);
        if (label != NULL) {
            lv_label_set_text(label, labels[i]);
            lv_obj_set_style_text_color(label,
                                        ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                        LV_PART_MAIN);
        }
    }
    rtc_editor_date_update_selected_label();
}

static void rtc_editor_date_show_view(rtc_date_view_t view)
{
    if (s_date_year_view != NULL) {
        lv_obj_set_hidden(s_date_year_view, view != RTC_DATE_VIEW_YEAR);
    }
    if (s_date_month_view != NULL) {
        lv_obj_set_hidden(s_date_month_view, view != RTC_DATE_VIEW_MONTH);
    }
    if (s_calendar != NULL) {
        lv_obj_set_hidden(s_calendar, view != RTC_DATE_VIEW_DAY);
    }

    for (int i = 0; i < 3; ++i) {
        if (s_date_tabs[i] == NULL) {
            continue;
        }

        const bool active = (int)view == i;
        lv_obj_set_style_border_color(
            s_date_tabs[i],
            active ? ui_theme_get_color(UI_THEME_COLOR_ACCENT)
                   : ui_theme_get_color(UI_THEME_COLOR_BORDER),
            LV_PART_MAIN);
        lv_obj_set_style_border_width(s_date_tabs[i], active ? 2 : 1, LV_PART_MAIN);
        lv_obj_set_style_bg_color(
            s_date_tabs[i],
            ui_theme_get_color(active ? UI_THEME_COLOR_PANEL
                                      : UI_THEME_COLOR_CARD),
            LV_PART_MAIN);
        lv_obj_set_style_text_color(
            s_date_tabs[i], ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
        lv_obj_t *label = lv_obj_get_child(s_date_tabs[i], 0);
        if (label != NULL) {
            lv_obj_set_style_text_color(label,
                                        ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                        LV_PART_MAIN);
        }
    }
    rtc_editor_date_update_tabs();
}

static void rtc_editor_date_tab_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    const rtc_date_view_t view =
        (rtc_date_view_t)(intptr_t)lv_event_get_user_data(event);
    rtc_editor_date_show_view(view);
}

static void rtc_editor_year_page_refresh(void)
{
    if (s_year_range_label == NULL) {
        return;
    }

    const int32_t last_year =
        (s_year_page_start + 11 > 2099) ? 2099 : s_year_page_start + 11;
    char range_text[24];
    (void)snprintf(range_text, sizeof(range_text), "%ld - %ld",
                   (long)s_year_page_start, (long)last_year);
    lv_label_set_text(s_year_range_label, range_text);

    for (int i = 0; i < 12; ++i) {
        if (s_year_buttons[i] == NULL) {
            continue;
        }

        const int32_t year = s_year_page_start + i;
        if (year > 2099) {
            lv_obj_set_hidden(s_year_buttons[i], true);
            continue;
        }

        lv_obj_set_hidden(s_year_buttons[i], false);
        lv_obj_t *label = lv_obj_get_child(s_year_buttons[i], 0);
        if (label != NULL) {
            char year_text[8];
            (void)snprintf(year_text, sizeof(year_text), "%u", (unsigned)(uint16_t)year);
            lv_label_set_text(label, year_text);
        }

        const bool selected = year == (int32_t)s_selected_date.year;
        lv_obj_set_style_border_color(
            s_year_buttons[i],
            selected ? ui_theme_get_color(UI_THEME_COLOR_ACCENT)
                     : ui_theme_get_color(UI_THEME_COLOR_BORDER),
            LV_PART_MAIN);
        lv_obj_set_style_border_width(s_year_buttons[i], selected ? 2 : 1,
                                      LV_PART_MAIN);
    }
}

static void rtc_editor_year_page_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    const intptr_t value = (intptr_t)lv_event_get_user_data(event);
    if (value == -1 || value == -2) {
        const int32_t next_start = s_year_page_start + (value == -1 ? -12 : 12);
        if (next_start >= 2000 && next_start <= 2096) {
            s_year_page_start = next_start;
            rtc_editor_year_page_refresh();
        }
        return;
    }

    lv_obj_t *button = lv_event_get_current_target_obj(event);
    lv_obj_t *label = lv_obj_get_child(button, 0);
    if (label == NULL) {
        return;
    }

    const long selected_year = strtol(lv_label_get_text(label), NULL, 10);
    if (selected_year < 2000 || selected_year > 2099) {
        return;
    }

    s_selected_date.year = (uint16_t)selected_year;
    rtc_editor_clamp_selected_day();
    s_date_day_was_selected = false;
    rtc_editor_update_calendar_selection();
    rtc_editor_year_page_refresh();
    rtc_editor_date_show_view(RTC_DATE_VIEW_DAY);
}

static void rtc_editor_month_page_refresh(void)
{
    if (s_date_month_view == NULL) {
        return;
    }

    for (int month = 1; month <= 12; ++month) {
        lv_obj_t *button = lv_obj_get_child(s_date_month_view, month - 1);
        if (button == NULL) {
            continue;
        }

        const bool selected = month == s_selected_date.month;
        lv_obj_set_style_border_color(
            button,
            selected ? ui_theme_get_color(UI_THEME_COLOR_ACCENT)
                     : ui_theme_get_color(UI_THEME_COLOR_BORDER),
            LV_PART_MAIN);
        lv_obj_set_style_border_width(button, selected ? 2 : 1, LV_PART_MAIN);
    }
}

static void rtc_editor_month_select_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    const intptr_t month = (intptr_t)lv_event_get_user_data(event);
    if (month < 1 || month > 12) {
        return;
    }

    s_selected_date.month = (uint8_t)month;
    rtc_editor_clamp_selected_day();
    s_date_day_was_selected = false;
    rtc_editor_update_calendar_selection();
    rtc_editor_month_page_refresh();
    rtc_editor_date_show_view(RTC_DATE_VIEW_DAY);
}

static void rtc_editor_create_date_tabs(lv_obj_t *dialog)
{
    static const char *initial_labels[] = {"YEAR", "MONTH", "DAY"};

    for (int i = 0; i < 3; ++i) {
        s_date_tabs[i] = ui_button_create_cancelable(dialog);
        lv_obj_set_size(s_date_tabs[i], 92, 24);
        const int32_t tab_x = (i == RTC_DATE_VIEW_DAY) ? 8
                              : (i == RTC_DATE_VIEW_MONTH) ? 106 : 204;
        lv_obj_set_pos(s_date_tabs[i], tab_x, 5);
        rtc_editor_style_button(s_date_tabs[i]);

        lv_obj_t *label = lv_label_create(s_date_tabs[i]);
        lv_label_set_text(label, initial_labels[i]);
        lv_obj_set_width(label, 86);
        lv_obj_set_style_text_font(label, UI_FONT_REGULAR(8), LV_PART_MAIN);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_center(label);

        lv_obj_add_event_cb(s_date_tabs[i], rtc_editor_date_tab_event_cb,
                            LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

static lv_obj_t *rtc_editor_create_year_nav_button(lv_obj_t *parent,
                                                       int32_t x,
                                                       const char *text,
                                                       intptr_t direction)
{
    lv_obj_t *button = ui_button_create_cancelable(parent);
    lv_obj_set_size(button, 52, 23);
    lv_obj_set_pos(button, x, 5);
    rtc_editor_style_button(button);

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_center(label);
    lv_obj_add_event_cb(button, rtc_editor_year_page_event_cb,
                        LV_EVENT_CLICKED, (void *)direction);
    return button;
}

static void rtc_editor_create_year_view(lv_obj_t *dialog)
{
    s_date_year_view = rtc_editor_create_date_picker_view(dialog);

    (void)rtc_editor_create_year_nav_button(
        s_date_year_view, 8, "PREV", (intptr_t)-1);

    s_year_range_label = lv_label_create(s_date_year_view);
    lv_obj_set_width(s_year_range_label, 148);
    lv_obj_set_style_text_align(s_year_range_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_year_range_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_year_range_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(s_year_range_label, LV_ALIGN_TOP_MID, 0, 9);

    (void)rtc_editor_create_year_nav_button(
        s_date_year_view, 226, "NEXT", (intptr_t)-2);

    for (int i = 0; i < 12; ++i) {
        const int32_t column = i % 4;
        const int32_t row = i / 4;
        lv_obj_t *button = ui_button_create_cancelable(s_date_year_view);
        lv_obj_set_size(button, 64, 30);
        lv_obj_set_pos(button, 7 + column * 68, 36 + row * 34);
        rtc_editor_style_button(button);

        lv_obj_t *label = lv_label_create(button);
        lv_label_set_text(label, "2000");
        lv_obj_set_style_text_font(label, UI_FONT_REGULAR(10), LV_PART_MAIN);
        lv_obj_center(label);
        lv_obj_add_event_cb(button, rtc_editor_year_page_event_cb,
                            LV_EVENT_CLICKED, NULL);
        s_year_buttons[i] = button;
    }

    s_year_page_start = 2000 +
        (((int32_t)s_selected_date.year - 2000) / 12) * 12;
    rtc_editor_year_page_refresh();
}

static void rtc_editor_create_month_view(lv_obj_t *dialog)
{
    s_date_month_view = rtc_editor_create_date_picker_view(dialog);

    for (int month = 1; month <= 12; ++month) {
        const int32_t index = month - 1;
        const int32_t column = index % 3;
        const int32_t row = index / 3;
        lv_obj_t *button = ui_button_create_cancelable(s_date_month_view);
        /* Three columns and four rows fit within the padded picker view. */
        lv_obj_set_size(button, 84, 29);
        lv_obj_set_pos(button, 6 + column * 90, 6 + row * 33);
        rtc_editor_style_button(button);

        lv_obj_t *label = lv_label_create(button);
        lv_label_set_text(label, s_month_names[index]);
        lv_obj_set_style_text_font(label, UI_FONT_REGULAR(8), LV_PART_MAIN);
        lv_obj_center(label);
        lv_obj_add_event_cb(button, rtc_editor_month_select_event_cb,
                            LV_EVENT_CLICKED, (void *)(intptr_t)month);

        const bool selected = month == s_selected_date.month;
        lv_obj_set_style_border_color(
            button,
            selected ? ui_theme_get_color(UI_THEME_COLOR_ACCENT)
                     : ui_theme_get_color(UI_THEME_COLOR_BORDER),
            LV_PART_MAIN);
        lv_obj_set_style_border_width(button, selected ? 2 : 1, LV_PART_MAIN);
    }
    rtc_editor_month_page_refresh();
}

static void rtc_editor_open_date_popup_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    if (s_modal_overlay != NULL) {
        return;
    }

    lv_obj_t *dialog = rtc_editor_create_modal_overlay(RTC_DATE_DIALOG_W,
                                                        RTC_DATE_DIALOG_H);
    if (dialog == NULL) {
        rtc_editor_close_modal();
        return;
    }

    lv_obj_add_event_cb(s_modal_overlay, rtc_editor_overlay_event_cb,
                        LV_EVENT_CLICKED, NULL);

    s_date_day_was_selected = false;
    rtc_editor_create_date_tabs(dialog);

#if LV_USE_CALENDAR
    /* DAY keeps the existing LVGL calendar, now with its own dedicated
     * Year and Month selectors above it instead of calendar arrow buttons. */
    s_calendar = lv_calendar_create(dialog);
    lv_obj_set_size(s_calendar, RTC_DATE_CALENDAR_W, RTC_DATE_CALENDAR_H);
    lv_obj_set_pos(s_calendar, 9, 34);
    lv_obj_set_style_text_font(s_calendar, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_calendar, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_calendar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_calendar, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(s_calendar, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(s_calendar, 6, LV_PART_MAIN);
    /*
     * LVGL implements the calendar dates as an internal button matrix.
     * Style that child, not the calendar wrapper, otherwise the day-number
     * buttons keep the default theme's black text and pale borders in dark mode.
     */
    lv_obj_t *calendar_buttons = lv_obj_get_child(s_calendar, 0);
    if (calendar_buttons != NULL) {
        lv_obj_set_style_bg_color(calendar_buttons,
                                  ui_theme_get_color(UI_THEME_COLOR_CARD),
                                  LV_PART_MAIN);
        lv_obj_set_style_bg_opa(calendar_buttons, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_text_color(calendar_buttons,
                                    ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                    LV_PART_MAIN);
        lv_obj_set_style_border_width(calendar_buttons, 0, LV_PART_MAIN);

        lv_obj_set_style_bg_color(calendar_buttons,
                                  ui_theme_get_color(UI_THEME_COLOR_CARD),
                                  LV_PART_ITEMS);
        lv_obj_set_style_bg_opa(calendar_buttons, LV_OPA_COVER,
                                LV_PART_ITEMS);
        lv_obj_set_style_text_color(calendar_buttons,
                                    ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                    LV_PART_ITEMS);
        lv_obj_set_style_border_color(calendar_buttons,
                                      ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                      LV_PART_ITEMS);
        lv_obj_set_style_border_width(calendar_buttons, 1, LV_PART_ITEMS);
        lv_obj_set_style_shadow_width(calendar_buttons, 0, LV_PART_ITEMS);
        lv_obj_set_style_radius(calendar_buttons, 5, LV_PART_ITEMS);

        lv_obj_set_style_bg_opa(calendar_buttons, LV_OPA_TRANSP,
                                LV_PART_ITEMS | LV_STATE_DISABLED);
        lv_obj_set_style_text_color(calendar_buttons,
                                    ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                    LV_PART_ITEMS | LV_STATE_DISABLED);
        lv_obj_set_style_border_opa(calendar_buttons, LV_OPA_TRANSP,
                                    LV_PART_ITEMS | LV_STATE_DISABLED);

        lv_obj_set_style_bg_color(calendar_buttons,
                                  ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                  LV_PART_ITEMS | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(calendar_buttons, LV_OPA_COVER,
                                LV_PART_ITEMS | LV_STATE_PRESSED);
        lv_obj_set_style_text_color(calendar_buttons, lv_color_white(),
                                    LV_PART_ITEMS | LV_STATE_PRESSED);
        lv_obj_set_style_border_color(calendar_buttons,
                                      ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                      LV_PART_ITEMS | LV_STATE_PRESSED);
    }
    lv_obj_add_event_cb(s_calendar, rtc_editor_calendar_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);
    rtc_editor_update_calendar_selection();
#endif

    rtc_editor_create_year_view(dialog);
    rtc_editor_create_month_view(dialog);
    rtc_editor_date_show_view(RTC_DATE_VIEW_DAY);

    s_modal_status_label = lv_label_create(dialog);
    lv_obj_set_width(s_modal_status_label, 130);
    lv_label_set_long_mode(s_modal_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_modal_status_label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_modal_status_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_pos(s_modal_status_label, 10, 194);
    rtc_editor_date_update_selected_label();

    rtc_editor_create_action_button(dialog, 148, 194, 67, LV_SYMBOL_CLOSE " CANCEL",
                                     rtc_editor_modal_cancel_event_cb, UI_COLOR_RED);
    rtc_editor_create_action_button(dialog, 225, 194, 67, LV_SYMBOL_OK " SAVE",
                                     rtc_editor_date_save_event_cb, UI_COLOR_GREEN);
}

static void rtc_editor_open_time_popup_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    if (s_modal_overlay != NULL) {
        return;
    }

    lv_obj_t *dialog = rtc_editor_create_modal_overlay(RTC_TIME_DIALOG_W,
                                                        RTC_TIME_DIALOG_H);
    if (dialog == NULL) {
        rtc_editor_close_modal();
        return;
    }

    lv_obj_add_event_cb(s_modal_overlay, rtc_editor_overlay_event_cb,
                        LV_EVENT_CLICKED, NULL);

    s_time_format_button = ui_button_create_cancelable(dialog);
    lv_obj_set_size(s_time_format_button, 78, 22);
    lv_obj_set_pos(s_time_format_button, 10, 188);
    rtc_editor_style_button(s_time_format_button);
    lv_obj_t *format_label = lv_label_create(s_time_format_button);
    lv_label_set_text(format_label, ui_time_format_is_24_hour() ? "24-HOUR" : "12-HOUR");
    lv_obj_set_style_text_font(format_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_center(format_label);
    lv_obj_add_event_cb(s_time_format_button, rtc_editor_time_format_event_cb,
                        LV_EVENT_CLICKED, NULL);

    const int32_t hour_display = ui_time_format_is_24_hour()
                                     ? s_initial_time.tm_hour
                                     : rtc_editor_hour_to_12h(s_initial_time.tm_hour);
    s_time_is_pm = s_initial_time.tm_hour >= 12;

    const char *field_names[] = {"HOUR", "MINUTES", "SECONDS"};
    const int32_t field_x[] = {8, 108, 208};
    for (int i = 0; i < 3; ++i) {
        lv_obj_t *label = lv_label_create(dialog);
        lv_label_set_text(label, field_names[i]);
        lv_obj_set_style_text_font(label, UI_FONT_REGULAR(8), LV_PART_MAIN);
        lv_obj_set_style_text_color(label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
        lv_obj_set_width(label, 88);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_set_pos(label, field_x[i], 8);
    }

    s_hour_roller = rtc_editor_create_roller(dialog, 8, 24,
                                               ui_time_format_is_24_hour() ? 0 : 1,
                                               ui_time_format_is_24_hour() ? 23 : 12,
                                               hour_display);
    s_minute_roller = rtc_editor_create_roller(dialog, 108, 24, 0, 59,
                                                 s_initial_time.tm_min);
    s_second_roller = rtc_editor_create_roller(dialog, 208, 24, 0, 59,
                                                 s_initial_time.tm_sec);

    s_ampm_button = ui_button_create_cancelable(dialog);
    lv_obj_set_size(s_ampm_button, 72, 22);
    lv_obj_set_pos(s_ampm_button, 116, 144);
    rtc_editor_style_button(s_ampm_button);
    lv_obj_t *ampm_label = lv_label_create(s_ampm_button);
    lv_label_set_text(ampm_label, s_time_is_pm ? "PM" : "AM");
    lv_obj_set_style_text_font(ampm_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_center(ampm_label);
    lv_obj_add_event_cb(s_ampm_button, rtc_editor_ampm_event_cb,
                        LV_EVENT_CLICKED, NULL);
    lv_obj_set_hidden(s_ampm_button, ui_time_format_is_24_hour());

    s_modal_status_label = lv_label_create(dialog);
    lv_obj_set_width(s_modal_status_label, 284);
    lv_label_set_long_mode(s_modal_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_modal_status_label,
                      ui_time_format_is_24_hour() ? "24-HOUR TIME" : "12-HOUR TIME");
    lv_obj_set_style_text_font(s_modal_status_label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_modal_status_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_modal_status_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_pos(s_modal_status_label, 10, 168);

    rtc_editor_create_action_button(dialog, 148, 188, 67, LV_SYMBOL_CLOSE " CANCEL",
                                     rtc_editor_modal_cancel_event_cb, UI_COLOR_RED);
    rtc_editor_create_action_button(dialog, 225, 188, 67, LV_SYMBOL_OK " SAVE",
                                     rtc_editor_time_save_event_cb, UI_COLOR_GREEN);
}

static lv_obj_t *rtc_editor_create_overview_card(lv_obj_t *parent,
                                                  int32_t x,
                                                  const char *heading_text,
                                                  lv_obj_t **value_label,
                                                  lv_event_cb_t callback)
{
    lv_obj_t *card = ui_button_create_cancelable(parent);
    lv_obj_set_size(card, 140, RTC_CARD_HEIGHT);
    lv_obj_set_pos(card, x, RTC_CARD_Y);
    rtc_editor_style_button(card);
    lv_obj_set_style_radius(card, 8, LV_PART_MAIN);

    lv_obj_t *heading = lv_label_create(card);
    lv_label_set_text(heading, ui_language_translate_text(heading_text));
    lv_obj_set_width(heading, 128);
    lv_obj_set_style_text_font(heading, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(heading, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(heading, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(heading, LV_ALIGN_TOP_MID, 0, 8);

    *value_label = lv_label_create(card);
    lv_obj_set_width(*value_label, 128);
    lv_label_set_long_mode(*value_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(*value_label, UI_FONT_SEMIBOLD(12), LV_PART_MAIN);
    lv_obj_set_style_text_color(*value_label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_text_align(*value_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(*value_label, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t *hint = lv_label_create(card);
    lv_label_set_text(hint, ui_language_translate_text("TAP TO EDIT"));
    lv_obj_set_width(hint, 128);
    lv_obj_set_style_text_font(hint, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -8);

    lv_obj_add_event_cb(card, callback, LV_EVENT_CLICKED, NULL);
    return card;
}

lv_obj_t *rtc_editor_create(lv_obj_t *parent,
                            rtc_editor_back_cb_t back_cb,
                            void *user_data)
{
    if (parent == NULL) {
        return NULL;
    }
    if (s_page != NULL) {
        return s_page;
    }

    s_back_cb = back_cb;
    s_back_user_data = user_data;
    rtc_editor_seed_fallback_time();

    s_selected_date.year = (uint16_t)(s_initial_time.tm_year + 1900);
    s_selected_date.month = (uint8_t)(s_initial_time.tm_mon + 1);
    s_selected_date.day = (uint8_t)s_initial_time.tm_mday;

    s_page = lv_obj_create(parent);
    lv_obj_set_size(s_page, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_page, 0, 0);
    lv_obj_set_style_bg_opa(s_page, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_page, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_page, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(s_page, false);

    lv_obj_t *back_button = ui_button_create_cancelable(s_page);
    lv_obj_set_size(back_button, 56, 24);
    lv_obj_set_pos(back_button, 8, 4);
    lv_obj_set_style_bg_color(back_button, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(back_button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(back_button, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(back_button, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(back_button, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(back_button, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(back_button, 4, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(back_button, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_shadow_offset_y(back_button, 2, LV_PART_MAIN);
    lv_obj_set_style_text_color(back_button, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_t *back_label = lv_label_create(back_button);
    lv_label_set_text(back_label, ui_language_translate_text(LV_SYMBOL_LEFT " BACK"));
    lv_obj_set_style_text_font(back_label, UI_FONT_MEDIUM(10), LV_PART_MAIN);
    lv_obj_center(back_label);
    lv_obj_add_event_cb(back_button, rtc_editor_back_event_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = rtc_editor_create_header_label(s_page, "DATE & TIME");

    (void)title;
    rtc_editor_create_overview_card(s_page, 12, "DATE",
                                    &s_date_value_label,
                                    rtc_editor_open_date_popup_event_cb);
    rtc_editor_create_overview_card(s_page, 168, "TIME",
                                    &s_time_value_label,
                                    rtc_editor_open_time_popup_event_cb);

    s_overview_status_label = lv_label_create(s_page);
    lv_obj_set_width(s_overview_status_label, 296);
    lv_label_set_long_mode(s_overview_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_overview_status_label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_pos(s_overview_status_label, 12, 164);

    s_network_time_button = ui_button_create_cancelable(s_page);
    lv_obj_set_size(s_network_time_button,
                    RTC_NETWORK_TIME_BUTTON_WIDTH,
                    RTC_NETWORK_TIME_BUTTON_HEIGHT);
    // lv_obj_set_pos(s_network_time_button,
    //                LV_ALIGN_BOTTOM_RIGHT,
    //                RTC_NETWORK_TIME_BUTTON_Y);
    lv_obj_align(s_network_time_button, LV_ALIGN_BOTTOM_RIGHT,
                 -RTC_NETWORK_TIME_BUTTON_RIGHT_MARGIN, -10);
    rtc_editor_style_button(s_network_time_button);
    lv_obj_set_style_radius(s_network_time_button, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_network_time_button, 0, LV_PART_MAIN);
    s_network_time_button_label = lv_label_create(s_network_time_button);
    lv_label_set_text(s_network_time_button_label, "USE NETWORK TIME: FALSE");
    lv_obj_set_style_text_font(s_network_time_button_label,
                               UI_FONT_MEDIUM(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_network_time_button_label,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_center(s_network_time_button_label);
    if (s_network_time_callback != NULL) {
        lv_obj_add_event_cb(s_network_time_button,
                            rtc_editor_network_time_button_event_cb,
                            LV_EVENT_CLICKED, NULL);
    }

    lv_obj_set_hidden(s_page, true);
    rtc_editor_refresh();
    return s_page;
}
