#include "widgets/status_bar.h"
#include "widgets/ui_components.h"

#include <stdio.h>

static lv_obj_t *s_datetime_label;
static lv_obj_t *s_connection_label;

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

    s_datetime_label = lv_label_create(bar);
    lv_label_set_text(s_datetime_label, "--:--  -- ---");
    lv_obj_set_style_text_font(s_datetime_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_datetime_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_datetime_label, LV_ALIGN_LEFT_MID, 8, 0);

    s_connection_label = lv_label_create(bar);
    lv_label_set_text(s_connection_label, "Wi-Fi off  --.-°C");
    lv_obj_set_style_text_font(s_connection_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_connection_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_width(s_connection_label, 125);
    lv_obj_set_style_text_align(s_connection_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(s_connection_label, LV_ALIGN_RIGHT_MID, -7, 0);
}

void status_bar_update(const lvgl_master_status_t *status)
{
    if (s_datetime_label == NULL || s_connection_label == NULL) {
        return;
    }

    char datetime[48];
    char connection[40];

    const char *time_text = (status != NULL && status->time_text != NULL)
                                ? status->time_text : "--:--";
    const char *date_text = (status != NULL && status->date_text != NULL)
                                ? status->date_text : "-- ---";
    (void)snprintf(datetime, sizeof(datetime), "%s  %s", time_text, date_text);

    bool wifi_connected = status != NULL && status->wifi_connected;
    if (status != NULL && status->temperature_valid) {
        (void)snprintf(connection, sizeof(connection), "%s  %.1f°C",
                       wifi_connected ? LV_SYMBOL_WIFI : "Wi-Fi off",
                       (double)status->temperature_c);
    } else {
        (void)snprintf(connection, sizeof(connection), "%s  --.-°C",
                       wifi_connected ? LV_SYMBOL_WIFI : "Wi-Fi off");
    }

    lv_label_set_text(s_datetime_label, datetime);
    lv_label_set_text(s_connection_label, connection);
    lv_obj_set_style_text_color(s_connection_label,
                                lv_color_hex(wifi_connected ? UI_COLOR_GREEN : UI_COLOR_MUTED),
                                LV_PART_MAIN);
}
