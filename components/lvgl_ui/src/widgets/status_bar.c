#include "widgets/status_bar.h"
#include "widgets/ui_components.h"

#include <stdio.h>

static lv_obj_t *s_datetime_label;
static lv_obj_t *s_wifi_label;
static lv_obj_t *s_wifi_icon_label;
static lv_obj_t *s_temperature_label;
static lv_obj_t *s_theme_label;
static bool s_wifi_connected;
static bool s_wifi_connecting;

static void configure_status_group(lv_obj_t *group, int32_t width)
{
    lv_obj_set_size(group, width, 25);
    lv_obj_set_style_bg_opa(group, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(group, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(group, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(group, 3, LV_PART_MAIN);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(group,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(group, false);
}

void status_bar_create(lv_obj_t *parent)
{
    if (parent == NULL) {
        return;
    }

    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_set_size(bar, lv_pct(100), 25);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(UI_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(bar, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(bar, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(bar, false);

    /*
     * Four-zone layout for the 320px display:
     *
     *   [date/time] [language + tint + theme] [Wi-Fi mode + icon] [temp]
     *
     * The two middle groups are placed on opposite sides of the center.
     * Their offsets leave room for the edge-anchored date and temperature.
     */

    /* Far left: date and time. */
    s_datetime_label = lv_label_create(bar);
    lv_label_set_text(s_datetime_label, "--:--  -- ---");
    lv_obj_set_width(s_datetime_label, 76);
    lv_obj_set_style_text_font(s_datetime_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_datetime_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_datetime_label, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN);
    lv_obj_align(s_datetime_label, LV_ALIGN_LEFT_MID, 4, 0);

    /* Center-left: language, theme symbol and active theme. */
    lv_obj_t *language_theme_group = lv_obj_create(bar);
    configure_status_group(language_theme_group, 74);
    lv_obj_align(language_theme_group, LV_ALIGN_CENTER, -42, 0);

    lv_obj_t *language_label = lv_label_create(language_theme_group);
    lv_label_set_text(language_label, "EN");
    lv_obj_set_style_text_font(language_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(language_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);

    lv_obj_t *theme_symbol = lv_label_create(language_theme_group);
    lv_label_set_text(theme_symbol, LV_SYMBOL_TINT);
    lv_obj_set_style_text_font(theme_symbol, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(theme_symbol, lv_color_hex(UI_COLOR_ACCENT), LV_PART_MAIN);

    s_theme_label = lv_label_create(language_theme_group);
    lv_label_set_text(s_theme_label, "Dark");
    lv_obj_set_style_text_font(s_theme_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_theme_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);

    /* Center-right: Wi-Fi mode and mode-colored Wi-Fi symbol. */
    lv_obj_t *wifi_group = lv_obj_create(bar);
    configure_status_group(wifi_group, 82);
    lv_obj_align(wifi_group, LV_ALIGN_CENTER, 48, 0);

    s_wifi_label = lv_label_create(wifi_group);
    lv_label_set_text(s_wifi_label, "Wi-Fi off");
    lv_obj_set_width(s_wifi_label, 49);
    lv_obj_set_style_text_font(s_wifi_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_wifi_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_wifi_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);

    s_wifi_icon_label = lv_label_create(wifi_group);
    lv_label_set_text(s_wifi_icon_label, LV_SYMBOL_WIFI);
    lv_obj_set_width(s_wifi_icon_label, 14);
    lv_obj_set_style_text_font(s_wifi_icon_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_wifi_icon_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_wifi_icon_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);

    /* Far right: temperature. */
    s_temperature_label = lv_label_create(bar);
    lv_label_set_text(s_temperature_label, "--.-°C");
    lv_obj_set_width(s_temperature_label, 43);
    lv_obj_set_style_text_font(s_temperature_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_temperature_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_temperature_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(s_temperature_label, LV_ALIGN_RIGHT_MID, -4, 0);
}

void status_bar_set_theme(bool dark)
{
    if (s_theme_label != NULL) {
        lv_label_set_text(s_theme_label, dark ? "Dark" : "Light");
    }
}

void status_bar_set_wifi_state(bool connected, bool connecting)
{
    s_wifi_connected = connected;
    s_wifi_connecting = connecting && !connected;

    if (s_wifi_label == NULL || s_wifi_icon_label == NULL) {
        return;
    }

    const char *text = connected ? "Wi-Fi STA"
                       : connecting ? "Wi-Fi..."
                                    : "Wi-Fi off";
    const uint32_t color = connected ? UI_COLOR_GREEN
                           : connecting ? UI_COLOR_ACCENT
                                        : UI_COLOR_MUTED;
    const lv_color_t text_color = lv_color_hex(color);

    lv_label_set_text(s_wifi_label, text);
    lv_obj_set_style_text_color(s_wifi_label, text_color, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_wifi_icon_label, text_color, LV_PART_MAIN);
}

void status_bar_update(const lvgl_master_status_t *status)
{
    if (s_datetime_label == NULL || s_wifi_label == NULL ||
        s_wifi_icon_label == NULL || s_temperature_label == NULL) {
        return;
    }

    char datetime[48];
    char temperature[20];

    const char *time_text = (status != NULL && status->time_text != NULL)
                                ? status->time_text : "--:--";
    const char *date_text = (status != NULL && status->date_text != NULL)
                                ? status->date_text : "-- ---";
    (void)snprintf(datetime, sizeof(datetime), "%s  %s", time_text, date_text);

    const bool wifi_ap = status != NULL && status->wifi_ap_mode;
    const bool wifi_sta = (s_wifi_connected ||
                           (status != NULL && status->wifi_connected)) && !wifi_ap;
    const bool wifi_connecting = s_wifi_connecting && !wifi_ap && !wifi_sta;

    const char *wifi_mode_text = wifi_ap ? "Wi-Fi AP"
                                : wifi_sta ? "Wi-Fi STA"
                                : wifi_connecting ? "Wi-Fi..."
                                                  : "Wi-Fi off";
    const uint32_t wifi_color = wifi_ap ? 0x38BDF8
                              : wifi_sta ? UI_COLOR_GREEN
                              : wifi_connecting ? UI_COLOR_ACCENT
                                                : UI_COLOR_MUTED;

    if (status != NULL && status->temperature_valid) {
        (void)snprintf(temperature, sizeof(temperature), "%.1f°C",
                       (double)status->temperature_c);
    } else {
        (void)snprintf(temperature, sizeof(temperature), "--.-°C");
    }

    lv_label_set_text(s_datetime_label, datetime);
    lv_label_set_text(s_wifi_label, wifi_mode_text);
    lv_label_set_text(s_temperature_label, temperature);

    const lv_color_t mode_color = lv_color_hex(wifi_color);
    lv_obj_set_style_text_color(s_wifi_label, mode_color, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_wifi_icon_label, mode_color, LV_PART_MAIN);
}
