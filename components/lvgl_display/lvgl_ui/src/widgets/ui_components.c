#include "widgets/ui_components.h"
#include "widgets/ui_language.h"
#include "widgets/ui_theme.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#define UI_STATUS_RED   0xFF0000
#define UI_STATUS_BLUE  0x0000FF
#define UI_STATUS_GREEN 0x00FF00

static lv_obj_t *s_device_status_dots[UI_DEVICE_SOURCE_COUNT];
static uint32_t s_device_status_colors[UI_DEVICE_SOURCE_COUNT];
static bool s_device_status_color_valid[UI_DEVICE_SOURCE_COUNT];

#define UI_TREND_CHART_REGISTRY_CAPACITY 8U
static ui_trend_chart_t *s_trend_charts[UI_TREND_CHART_REGISTRY_CAPACITY];
static size_t s_trend_chart_count;

static void label_set_text_if_changed(lv_obj_t *label, const char *text)
{
    if (label == NULL) return;

    const char *next = text != NULL ? text : "";
    const char *current = lv_label_get_text(label);
    if (current == NULL || strcmp(current, next) != 0) {
        lv_label_set_text(label, next);
    }
}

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
        s_device_status_colors[source] = UI_STATUS_RED;
        s_device_status_color_valid[source] = true;
    }

    /* File Manager reports SD, internal LittleFS, and protected NVS with separate dots. */
    if (source == UI_DEVICE_SOURCE_SD_CARD) {
        const ui_device_source_t extra_sources[] = {
            UI_DEVICE_SOURCE_LITTLEFS, UI_DEVICE_SOURCE_NVS_FLASH
        };
        const int16_t offsets[] = {-15, -29};
        for (size_t index = 0U; index < sizeof(extra_sources) / sizeof(extra_sources[0]); ++index) {
            const ui_device_source_t extra_source = extra_sources[index];
            lv_obj_t *extra_dot = lv_obj_create(header);
            lv_obj_set_size(extra_dot, 8, 8);
            lv_obj_set_style_bg_color(extra_dot, lv_color_hex(UI_STATUS_RED), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(extra_dot, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_border_width(extra_dot, 0, LV_PART_MAIN);
            lv_obj_set_style_radius(extra_dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
            lv_obj_set_style_pad_all(extra_dot, 0, LV_PART_MAIN);
            lv_obj_set_scrollable(extra_dot, false);
            lv_obj_align(extra_dot, LV_ALIGN_TOP_RIGHT, offsets[index], 4);
            s_device_status_dots[extra_source] = extra_dot;
            s_device_status_colors[extra_source] = UI_STATUS_RED;
            s_device_status_color_valid[extra_source] = true;
        }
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

    /* Reapplying the same local style invalidates the object unnecessarily. */
    if (s_device_status_color_valid[source] &&
        s_device_status_colors[source] == color) {
        return;
    }

    s_device_status_colors[source] = color;
    s_device_status_color_valid[source] = true;
    const lv_color_t indicator_color = color == UI_STATUS_GREEN
        ? ui_theme_get_color(UI_THEME_COLOR_BRIGHT_GREEN)
        : lv_color_hex(color);
    lv_obj_set_style_bg_color(dot, indicator_color, LV_PART_MAIN);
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
    ui_language_mark_dynamic_label(card->value_label);
    lv_label_set_text(card->value_label, "--");
    set_label_font(card->value_label, &lv_font_montserrat_16, UI_COLOR_TEXT);
    lv_obj_align(card->value_label, LV_ALIGN_BOTTOM_LEFT, 1, 0);

    card->unit_label = lv_label_create(card->root);
    ui_language_mark_dynamic_label(card->unit_label);
    lv_label_set_text(card->unit_label, unit != NULL ? unit : "");
    lv_obj_set_style_text_font(card->unit_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(card->unit_label,
                                ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                LV_PART_MAIN);
    lv_obj_align(card->unit_label, LV_ALIGN_BOTTOM_RIGHT, -1, -2);
}

void ui_metric_card_set_value(ui_metric_card_t *card, bool valid, float value, unsigned decimals)
{
    if (card == NULL || card->value_label == NULL) return;
    if (!valid) {
        label_set_text_if_changed(card->value_label, "--");
        return;
    }

    char buffer[24];
    if (decimals == 0U) (void)snprintf(buffer, sizeof(buffer), "%.0f", (double)value);
    else if (decimals == 1U) (void)snprintf(buffer, sizeof(buffer), "%.1f", (double)value);
    else (void)snprintf(buffer, sizeof(buffer), "%.2f", (double)value);
    label_set_text_if_changed(card->value_label, buffer);
}

void ui_metric_card_set_energy(ui_metric_card_t *card, bool valid, float energy_wh)
{
    if (card == NULL || card->unit_label == NULL) return;
    if (!valid) {
        ui_metric_card_set_value(card, false, 0.0f, 1U);
        label_set_text_if_changed(card->unit_label, "Wh");
        return;
    }

    if (energy_wh >= 1000.0f) {
        ui_metric_card_set_value(card, true, energy_wh / 1000.0f, 2U);
        label_set_text_if_changed(card->unit_label, "kWh");
    } else {
        ui_metric_card_set_value(card, true, energy_wh, 1U);
        label_set_text_if_changed(card->unit_label, "Wh");
    }
}

void ui_trend_chart_create(lv_obj_t *parent, const char *title,
                           const char *subtitle, bool with_forecast,
                           ui_trend_chart_t *chart)
{
    if (parent == NULL || chart == NULL) return;
    memset(chart, 0, sizeof(*chart));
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

    chart->history = lv_chart_add_series(
        chart->chart, ui_theme_get_color(UI_THEME_COLOR_ACCENT),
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

    if (s_trend_chart_count < UI_TREND_CHART_REGISTRY_CAPACITY) {
        bool already_registered = false;
        for (size_t i = 0U; i < s_trend_chart_count; ++i) {
            if (s_trend_charts[i] == chart) {
                already_registered = true;
                break;
            }
        }
        if (!already_registered) {
            s_trend_charts[s_trend_chart_count++] = chart;
        }
    }

    chart->empty_label = lv_label_create(chart->root);
    lv_label_set_text(chart->empty_label, "Waiting for telemetry");
    set_label_font(chart->empty_label, &lv_font_montserrat_10, UI_COLOR_MUTED);
    lv_obj_align(chart->empty_label, LV_ALIGN_CENTER, 0, 14);
    lv_obj_set_clickable(chart->empty_label, false);
}

void ui_components_refresh_theme(void)
{
    const lv_color_t accent = ui_theme_get_color(UI_THEME_COLOR_ACCENT);
    for (size_t i = 0U; i < s_trend_chart_count; ++i) {
        ui_trend_chart_t *chart = s_trend_charts[i];
        if (chart != NULL && chart->chart != NULL && chart->history != NULL) {
            lv_chart_set_series_color(chart->chart, chart->history, accent);
        }
    }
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
    forecast_count = forecast != NULL && chart->has_forecast && chart->forecast != NULL
                         ? clamp_sample_count(forecast_count) : 0U;

    int32_t next_history[UI_CHART_POINT_COUNT];
    int32_t next_forecast[UI_CHART_POINT_COUNT];
    for (size_t i = 0; i < UI_CHART_POINT_COUNT; ++i) {
        next_history[i] = LV_CHART_POINT_NONE;
        next_forecast[i] = LV_CHART_POINT_NONE;
    }

    float max_value = chart->has_forecast ? 100.0f : 0.0f;
    for (size_t i = 0; i < history_count; ++i) {
        float sample = history[i];
        if (sample < 0.0f) sample = 0.0f;
        if (sample > max_value) max_value = sample;
        next_history[i] = (int32_t)(sample + 0.5f);
    }

    for (size_t i = 0; i < forecast_count; ++i) {
        float sample = forecast[i];
        if (sample < 0.0f) sample = 0.0f;
        if (sample > max_value) max_value = sample;
        next_forecast[i] = (int32_t)(sample + 0.5f);
    }

    int32_t next_range_max = chart->axis_range_max_cache;
    if (!chart->has_forecast) {
        next_range_max = (int32_t)(max_value * 1.2f) + 1;
        if (next_range_max < 10) next_range_max = 10;
    }

    const bool first_update = !chart->data_initialized;
    const bool history_changed =
        first_update ||
        chart->history_count_cache != history_count ||
        memcmp(chart->history_cache, next_history, sizeof(next_history)) != 0;
    const bool forecast_changed =
        chart->forecast != NULL &&
        (first_update ||
         chart->forecast_count_cache != forecast_count ||
         memcmp(chart->forecast_cache, next_forecast, sizeof(next_forecast)) != 0);
    const bool range_changed =
        !chart->has_forecast &&
        (first_update || chart->axis_range_max_cache != next_range_max);
    const bool has_data = history_count > 0U || forecast_count > 0U;
    const bool empty_state_changed =
        first_update || lv_obj_is_hidden(chart->empty_label) != has_data;

    if (!history_changed && !forecast_changed &&
        !range_changed && !empty_state_changed) {
        return;
    }

    if (history_changed) {
        lv_chart_set_all_values(chart->chart, chart->history, LV_CHART_POINT_NONE);
        for (size_t i = 0; i < history_count; ++i) {
            lv_chart_set_series_value_by_id(chart->chart, chart->history,
                                            (uint32_t)i, next_history[i]);
        }
        memcpy(chart->history_cache, next_history, sizeof(next_history));
        chart->history_count_cache = (uint8_t)history_count;
    }

    if (forecast_changed) {
        lv_chart_set_all_values(chart->chart, chart->forecast, LV_CHART_POINT_NONE);
        for (size_t i = 0; i < forecast_count; ++i) {
            lv_chart_set_series_value_by_id(chart->chart, chart->forecast,
                                            (uint32_t)i, next_forecast[i]);
        }
        memcpy(chart->forecast_cache, next_forecast, sizeof(next_forecast));
        chart->forecast_count_cache = (uint8_t)forecast_count;
    }

    if (range_changed) {
        lv_chart_set_axis_range(chart->chart, LV_CHART_AXIS_PRIMARY_Y,
                                0, next_range_max);
        chart->axis_range_max_cache = next_range_max;
    }

    if (empty_state_changed) {
        lv_obj_set_hidden(chart->empty_label, has_data);
    }

    chart->data_initialized = true;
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

    ui_custom_battery_icon_set_level(icon, UI_BATTERY_ICON_EMPTY);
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

void ui_custom_battery_icon_set_percent(lv_obj_t *icon, bool valid,
                                        float state_of_charge_percent)
{
    if (!valid || !isfinite(state_of_charge_percent) ||
        state_of_charge_percent < 0.0f || state_of_charge_percent > 100.0f) {
        ui_custom_battery_icon_set_level(icon, UI_BATTERY_ICON_EMPTY);
        return;
    }

    const unsigned level = (unsigned)((state_of_charge_percent * 6.0f / 100.0f) + 0.5f);
    ui_custom_battery_icon_set_level(icon, (ui_battery_icon_level_t)level);
}
