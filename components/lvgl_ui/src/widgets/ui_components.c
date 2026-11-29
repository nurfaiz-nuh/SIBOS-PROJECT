#include "widgets/ui_components.h"

#include <stdio.h>
#include <stdint.h>

#define UI_CHART_POINT_COUNT 12U

#define UI_STATUS_RED   0xFF0000
#define UI_STATUS_BLUE  0x0000FF
#define UI_STATUS_GREEN 0x00FF00

static lv_obj_t *s_device_status_dots[UI_DEVICE_SOURCE_COUNT];

static void set_label_font(lv_obj_t *label, const lv_font_t *font, uint32_t color)
{
    lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_hex(color), LV_PART_MAIN);
}

lv_obj_t *ui_page_create(lv_obj_t *parent)
{
    lv_obj_t *page = lv_obj_create(parent);
    if (page == NULL) return NULL;

    lv_obj_set_size(page, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(page, lv_color_hex(UI_COLOR_BACKGROUND), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(page, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(page, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(page, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(page, 7, LV_PART_MAIN);
    lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(page, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(page, true);
    lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_OFF);
    return page;
}

void ui_page_add_header(lv_obj_t *page, const char *title, const char *subtitle,
                        ui_device_source_t source)
{
    if (page == NULL) return;

    lv_obj_t *header = lv_obj_create(page);
    lv_obj_set_size(header, lv_pct(100), 34);
    lv_obj_set_style_bg_opa(header, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(header, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(header, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(header, false);

    lv_obj_t *title_label = lv_label_create(header);
    lv_label_set_text(title_label, title != NULL ? title : "Screen");
    lv_obj_set_width(title_label, lv_pct(88));
    lv_label_set_long_mode(title_label, LV_LABEL_LONG_DOT);
    set_label_font(title_label, &lv_font_montserrat_16, UI_COLOR_TEXT);
    lv_obj_align(title_label, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *subtitle_label = lv_label_create(header);
    lv_label_set_text(subtitle_label, subtitle != NULL ? subtitle : "");
    lv_obj_set_width(subtitle_label, lv_pct(100));
    lv_label_set_long_mode(subtitle_label, LV_LABEL_LONG_DOT);
    set_label_font(subtitle_label, &lv_font_montserrat_10, UI_COLOR_MUTED);
    lv_obj_align(subtitle_label, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    /* Every page gets a dot. Pages without an implemented device source
     * keep the default RED state until their integration is added. */
    lv_obj_t *dot = lv_obj_create(header);
    lv_obj_set_size(dot, 9, 9);
    lv_obj_set_style_bg_color(dot, lv_color_hex(UI_STATUS_RED), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(dot, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dot, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(dot, false);
    lv_obj_align(dot, LV_ALIGN_TOP_RIGHT, -1, 4);
    if (source > UI_DEVICE_SOURCE_NONE && source < UI_DEVICE_SOURCE_COUNT) {
        s_device_status_dots[source] = dot;
    }

    /* File Lists represents two independent storage devices: SD is the
     * primary live indicator; NVS is a separate RED placeholder for now. */
    if (source == UI_DEVICE_SOURCE_SD_CARD) {
        lv_obj_t *nvs_dot = lv_obj_create(header);
        lv_obj_set_size(nvs_dot, 8, 8);
        lv_obj_set_style_bg_color(nvs_dot, lv_color_hex(UI_STATUS_RED), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(nvs_dot, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(nvs_dot, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(nvs_dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_pad_all(nvs_dot, 0, LV_PART_MAIN);
        lv_obj_set_scrollable(nvs_dot, false);
        lv_obj_align(nvs_dot, LV_ALIGN_TOP_RIGHT, -15, 4);
        s_device_status_dots[UI_DEVICE_SOURCE_NVS_FLASH] = nvs_dot;
    }
}

void ui_page_set_device_status(ui_device_source_t source, ui_device_status_t status)
{
    if (source <= UI_DEVICE_SOURCE_NONE || source >= UI_DEVICE_SOURCE_COUNT) return;
    lv_obj_t *dot = s_device_status_dots[source];
    if (dot == NULL) return;

    uint32_t color = UI_STATUS_RED;
    if (status == UI_DEVICE_STATUS_BLUE) color = UI_STATUS_BLUE;
    else if (status == UI_DEVICE_STATUS_GREEN) color = UI_STATUS_GREEN;
    lv_obj_set_style_bg_color(dot, lv_color_hex(color), LV_PART_MAIN);
}

void ui_metric_card_create(lv_obj_t *parent, const char *title,
                           const char *unit, ui_metric_card_t *card)
{
    if (parent == NULL || card == NULL) return;

    card->root = lv_obj_create(parent);
    lv_obj_set_size(card->root, lv_pct(48), 57);
    lv_obj_set_style_bg_color(card->root, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(card->root, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(card->root, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(card->root, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(card->root, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(card->root, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(card->root, false);

    lv_obj_t *title_label = lv_label_create(card->root);
    lv_label_set_text(title_label, title != NULL ? title : "Metric");
    set_label_font(title_label, &lv_font_montserrat_10, UI_COLOR_MUTED);
    lv_obj_align(title_label, LV_ALIGN_TOP_LEFT, 1, 0);

    card->value_label = lv_label_create(card->root);
    lv_label_set_text(card->value_label, "--");
    set_label_font(card->value_label, &lv_font_montserrat_16, UI_COLOR_TEXT);
    lv_obj_align(card->value_label, LV_ALIGN_BOTTOM_LEFT, 1, 0);

    card->unit_label = lv_label_create(card->root);
    lv_label_set_text(card->unit_label, unit != NULL ? unit : "");
    set_label_font(card->unit_label, &lv_font_montserrat_10, UI_COLOR_ACCENT);
    lv_obj_align(card->unit_label, LV_ALIGN_BOTTOM_RIGHT, -1, -2);
}

void ui_metric_card_set_value(ui_metric_card_t *card, bool valid, float value, unsigned decimals)
{
    if (card == NULL || card->value_label == NULL) return;
    if (!valid) {
        lv_label_set_text(card->value_label, "--");
        return;
    }

    char buffer[24];
    if (decimals == 0U) (void)snprintf(buffer, sizeof(buffer), "%.0f", (double)value);
    else if (decimals == 1U) (void)snprintf(buffer, sizeof(buffer), "%.1f", (double)value);
    else (void)snprintf(buffer, sizeof(buffer), "%.2f", (double)value);
    lv_label_set_text(card->value_label, buffer);
}

void ui_metric_card_set_energy(ui_metric_card_t *card, bool valid, float energy_wh)
{
    if (card == NULL || card->unit_label == NULL) return;
    if (!valid) {
        ui_metric_card_set_value(card, false, 0.0f, 1U);
        lv_label_set_text(card->unit_label, "Wh");
        return;
    }

    if (energy_wh >= 1000.0f) {
        ui_metric_card_set_value(card, true, energy_wh / 1000.0f, 2U);
        lv_label_set_text(card->unit_label, "kWh");
    } else {
        ui_metric_card_set_value(card, true, energy_wh, 1U);
        lv_label_set_text(card->unit_label, "Wh");
    }
}

void ui_trend_chart_create(lv_obj_t *parent, const char *title,
                           const char *subtitle, bool with_forecast,
                           ui_trend_chart_t *chart)
{
    if (parent == NULL || chart == NULL) return;
    chart->has_forecast = with_forecast;

    chart->root = lv_obj_create(parent);
    lv_obj_set_size(chart->root, lv_pct(100), 126);
    lv_obj_set_style_bg_color(chart->root, lv_color_hex(UI_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(chart->root, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(chart->root, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(chart->root, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(chart->root, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(chart->root, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(chart->root, false);

    lv_obj_t *title_label = lv_label_create(chart->root);
    lv_label_set_text(title_label, title != NULL ? title : "Trend");
    set_label_font(title_label, &lv_font_montserrat_12, UI_COLOR_TEXT);
    lv_obj_align(title_label, LV_ALIGN_TOP_LEFT, 1, 0);

    lv_obj_t *subtitle_label = lv_label_create(chart->root);
    lv_label_set_text(subtitle_label, subtitle != NULL ? subtitle : "");
    set_label_font(subtitle_label, &lv_font_montserrat_10, UI_COLOR_MUTED);
    lv_obj_align(subtitle_label, LV_ALIGN_TOP_RIGHT, -1, 1);

    chart->chart = lv_chart_create(chart->root);
    lv_obj_set_size(chart->chart, lv_pct(100), 88);
    lv_obj_align(chart->chart, LV_ALIGN_BOTTOM_MID, 0, -1);
    lv_chart_set_type(chart->chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart->chart, UI_CHART_POINT_COUNT);
    lv_chart_set_axis_range(chart->chart, LV_CHART_AXIS_PRIMARY_Y, 0, with_forecast ? 100 : 1000);
    lv_chart_set_div_line_count(chart->chart, 3, 4);
    lv_obj_set_style_bg_color(chart->chart, lv_color_hex(UI_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(chart->chart, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(chart->chart, 0, LV_PART_MAIN);
    lv_obj_set_style_line_color(chart->chart, lv_color_hex(UI_COLOR_GRID), LV_PART_MAIN);
    lv_obj_set_style_line_opa(chart->chart, LV_OPA_50, LV_PART_MAIN);
    lv_obj_set_style_pad_left(chart->chart, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_right(chart->chart, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_top(chart->chart, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(chart->chart, 2, LV_PART_MAIN);

    chart->history = lv_chart_add_series(chart->chart,
                                         lv_color_hex(UI_COLOR_ACCENT),
                                         LV_CHART_AXIS_PRIMARY_Y);
    chart->forecast = NULL;
    if (chart->history != NULL) {
        lv_chart_set_all_values(chart->chart, chart->history, LV_CHART_POINT_NONE);
    }

    if (with_forecast) {
        chart->forecast = lv_chart_add_series(chart->chart,
                                              lv_color_hex(UI_COLOR_ORANGE),
                                              LV_CHART_AXIS_PRIMARY_Y);
        if (chart->forecast != NULL) {
            lv_chart_set_all_values(chart->chart, chart->forecast, LV_CHART_POINT_NONE);
        }
    }

    chart->empty_label = lv_label_create(chart->root);
    lv_label_set_text(chart->empty_label, "Waiting for telemetry");
    set_label_font(chart->empty_label, &lv_font_montserrat_10, UI_COLOR_MUTED);
    lv_obj_align(chart->empty_label, LV_ALIGN_CENTER, 0, 14);
    lv_obj_set_clickable(chart->empty_label, false);
}

static size_t clamp_sample_count(size_t count)
{
    return count > UI_CHART_POINT_COUNT ? UI_CHART_POINT_COUNT : count;
}

void ui_trend_chart_set_data(ui_trend_chart_t *chart, const float *history,
                             size_t history_count, const float *forecast,
                             size_t forecast_count)
{
    if (chart == NULL || chart->chart == NULL || chart->history == NULL) return;

    history_count = history != NULL ? clamp_sample_count(history_count) : 0U;
    forecast_count = forecast != NULL && chart->has_forecast
                         ? clamp_sample_count(forecast_count) : 0U;

    lv_chart_set_all_values(chart->chart, chart->history, LV_CHART_POINT_NONE);
    if (chart->forecast != NULL) {
        lv_chart_set_all_values(chart->chart, chart->forecast, LV_CHART_POINT_NONE);
    }

    float max_value = chart->has_forecast ? 100.0f : 0.0f;
    for (size_t i = 0; i < history_count; ++i) {
        float sample = history[i];
        if (sample < 0.0f) sample = 0.0f;
        if (sample > max_value) max_value = sample;
        lv_chart_set_series_value_by_id(chart->chart, chart->history,
                                        (uint32_t)i, (int32_t)(sample + 0.5f));
    }

    for (size_t i = 0; i < forecast_count && chart->forecast != NULL; ++i) {
        float sample = forecast[i];
        if (sample < 0.0f) sample = 0.0f;
        if (sample > max_value) max_value = sample;
        lv_chart_set_series_value_by_id(chart->chart, chart->forecast,
                                        (uint32_t)i, (int32_t)(sample + 0.5f));
    }

    if (!chart->has_forecast) {
        int32_t range_max = (int32_t)(max_value * 1.2f) + 1;
        if (range_max < 10) range_max = 10;
        lv_chart_set_axis_range(chart->chart, LV_CHART_AXIS_PRIMARY_Y, 0, range_max);
    }

    lv_obj_set_hidden(chart->empty_label, history_count > 0U || forecast_count > 0U);
    lv_chart_refresh(chart->chart);
}

/* Based on the Font Awesome 4.7 battery glyphs f240-f244 (CC BY 4.0).
 * The silhouette is widened slightly for legibility at sidebar size.
 * Source: https://fontawesome.com/v4/icon/battery-full
 */
lv_obj_t *ui_custom_battery_icon_create(lv_obj_t *parent)
{
    if (parent == NULL) return NULL;

    lv_obj_t *icon = lv_obj_create(parent);
    if (icon == NULL) return NULL;
    lv_obj_set_size(icon, 26, 14);
    /* Decorative only: pointer clicks should reach the parent button. */
    lv_obj_set_clickable(icon, false);
    lv_obj_set_style_bg_opa(icon, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(icon, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(icon, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(icon, false);

    lv_obj_t *body = lv_obj_create(icon);
    if (body == NULL) return icon;
    lv_obj_set_size(body, 24, 13);
    lv_obj_set_clickable(body, false);
    lv_obj_set_pos(body, 0, 1);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(body, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(body, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(body, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(body, false);

    lv_obj_t *fill = lv_obj_create(body);
    if (fill == NULL) return icon;
    lv_obj_set_size(fill, 11, 7);
    lv_obj_set_clickable(fill, false);
    lv_obj_set_pos(fill, 1, 1);
    lv_obj_set_style_bg_color(fill, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(fill, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(fill, 0, LV_PART_MAIN);

    lv_obj_t *terminal = lv_obj_create(icon);
    if (terminal == NULL) return icon;
    lv_obj_set_size(terminal, 4, 6);
    lv_obj_set_clickable(terminal, false);
    lv_obj_set_pos(terminal, 23, 4);
    lv_obj_set_style_bg_color(terminal, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(terminal, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(terminal, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(terminal, 1, LV_PART_MAIN);

    ui_custom_battery_icon_set_level(icon, UI_BATTERY_ICON_1);
    return icon;
}

void ui_custom_battery_icon_set_level(lv_obj_t *icon, ui_battery_icon_level_t level)
{
    static const int32_t widths[] = {0, 3, 6, 9, 12, 15, 18};
    if (icon == NULL || level < UI_BATTERY_ICON_EMPTY ||
        level > UI_BATTERY_ICON_FULL) return;

    lv_obj_t *body = lv_obj_get_child(icon, 0);
    if (body == NULL) return;
    lv_obj_t *fill = lv_obj_get_child(body, 0);
    if (fill != NULL) lv_obj_set_width(fill, widths[level]);
}
