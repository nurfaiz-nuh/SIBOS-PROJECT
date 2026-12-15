#include "screens/weather_screen.h"
#include "widgets/ui_components.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_language.h"
#include "widgets/weather_twemoji.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#ifndef CONFIG_OPEN_METEO_WEATHER_ENABLE
#define CONFIG_OPEN_METEO_WEATHER_ENABLE 0
#endif

#define W_METRICS 8
#define W_HOUR_CARDS 24
#define W_DAY_CARDS 15
#define W_DAY_METRICS 7
typedef struct { lv_obj_t *root; lv_obj_t *value; } w_metric_t;
typedef struct {
    lv_obj_t *root, *icon, *time, *temp;
    lv_obj_t *rain_chance, *rain_track, *rain_bar;
    lv_obj_t *rain_label, *precipitation, *details_rule;
    lv_obj_t *cloud_icon, *humidity_icon, *cloud_cover, *humidity;
} w_hour_t;
typedef struct {
    lv_obj_t *root, *date, *type;
    lv_obj_t *energy_stage, *energy_bar, *energy_label, *energy_value;
    lv_obj_t *energy_rule, *metrics;
    lv_obj_t *metric_rows[W_DAY_METRICS];
    lv_obj_t *metric_rules[W_DAY_METRICS];
    lv_obj_t *metric_labels[W_DAY_METRICS];
    lv_obj_t *metric_values[W_DAY_METRICS];
} w_day_t;

static lv_obj_t *s_dot, *s_status, *s_current_icon, *s_current_temp;
static lv_obj_t *s_current_condition, *s_location, *s_chart, *s_chart_empty;
static lv_chart_series_t *s_ghi, *s_gti;
static w_metric_t s_metric[W_METRICS];
static w_hour_t s_hours[W_HOUR_CARDS];
static w_day_t s_days[W_DAY_CARDS];
static bool s_created;

static void w_text(lv_obj_t *o, const char *text)
{
    if (o == NULL) return;
    const char *v = ui_language_translate_text(text ? text : "");
    const char *old = lv_label_get_text(o);
    if (old == NULL || strcmp(old, v) != 0) lv_label_set_text(o, v);
}
static lv_obj_t *w_label(lv_obj_t *parent, const char *text,
                         const lv_font_t *font, uint32_t color)
{
    lv_obj_t *o = lv_label_create(parent);
    lv_label_set_text(o, ui_language_translate_text(text ? text : ""));
    /* custom_font_get() returns NULL for sizes that are not generated.
     * Never allow a null font into LVGL's label layout/event path. */
    if (font == NULL) font = UI_FONT_REGULAR(8);
    lv_obj_set_style_text_font(o, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(o, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_width(o, lv_pct(100));
    lv_label_set_long_mode(o, LV_LABEL_LONG_DOT);
    return o;
}
static lv_obj_t *w_card(lv_obj_t *parent, int32_t width, int32_t height)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_size(o, width, height);
    lv_obj_set_style_bg_color(o, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(o, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(o, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(o, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(o, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(o, false);
    return o;
}
static lv_obj_t *w_rule(lv_obj_t *parent, lv_coord_t width)
{
    lv_obj_t *rule = lv_obj_create(parent);
    lv_obj_set_size(rule, width, 1);
    lv_obj_set_style_bg_color(rule, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(rule, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(rule, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(rule, false);
    return rule;
}
static lv_obj_t *w_strip(lv_obj_t *parent, int32_t height)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_set_size(o, lv_pct(100), height);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(o, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(o, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(o, 5, LV_PART_MAIN);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_scrollable(o, true);
    lv_obj_set_scroll_dir(o, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
    return o;
}
static void w_section(lv_obj_t *parent, const char *title, const char *hint)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, lv_pct(100), 15);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(row, false);
    lv_obj_t *a = w_label(row, title, UI_FONT_SEMIBOLD(10), UI_COLOR_TEXT);
    lv_obj_set_width(a, lv_pct(65));
    lv_obj_align(a, LV_ALIGN_LEFT_MID, 0, 0);
    if (hint) {
        lv_obj_t *b = w_label(row, hint, UI_FONT_REGULAR(8), UI_COLOR_MUTED);
        lv_obj_set_width(b, lv_pct(35));
        lv_obj_set_style_text_align(b, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
        lv_obj_align(b, LV_ALIGN_RIGHT_MID, 0, 0);
    }
}
static const lv_image_dsc_t *w_icon(int code, bool day, const char *time)
{
    if (code == 0) {
        if (time && time[11] == '0' && (time[12] == '5' || time[12] == '6')) return &weather_twemoji_sunrise;
        if (time && time[11] == '1' && (time[12] == '7' || time[12] == '8')) return &weather_twemoji_sunset;
        return day ? &weather_twemoji_sun : &weather_twemoji_moon;
    }
    if (code == 1 || code == 2) return &weather_twemoji_partly_cloudy;
    if (code == 3) return &weather_twemoji_cloud;
    if (code == 45 || code == 48) return &weather_twemoji_fog;
    if (code >= 51 && code <= 57) return &weather_twemoji_drizzle;
    if (code == 61 || code == 63) return &weather_twemoji_drizzle;
    if (code >= 65 && code <= 67) return &weather_twemoji_rain;
    if (code >= 71 && code <= 77) return &weather_twemoji_snow;
    if (code >= 80 && code <= 82) return &weather_twemoji_rain;
    if (code == 85 || code == 86) return &weather_twemoji_snow;
    if (code >= 95) return &weather_twemoji_thunderstorm;
    return &weather_twemoji_cloud;
}
static const char *w_condition(int code)
{
    if (code == 0) return "Clear sky";
    if (code == 1) return "Mainly clear";
    if (code == 2) return "Partly cloudy";
    if (code == 3) return "Overcast";
    if (code == 45 || code == 48) return "Fog";
    if (code >= 51 && code <= 55) return "Drizzle";
    if (code >= 56 && code <= 57) return "Freezing drizzle";
    if (code == 61 || code == 63) return "Rain";
    if (code >= 65 && code <= 67) return "Heavy / freezing rain";
    if (code >= 71 && code <= 77) return "Snowfall";
    if (code >= 80 && code <= 82) return "Rain showers";
    if (code == 85 || code == 86) return "Snow showers";
    if (code == 95) return "Thunderstorm";
    if (code >= 96) return "Thunderstorm with hail";
    return "Weather";
}
static void w_metric_create(lv_obj_t *parent, size_t n, const char *title)
{
    s_metric[n].root = w_card(parent, 78, 50);
    lv_obj_t *t = w_label(s_metric[n].root, title, UI_FONT_SEMIBOLD(8), UI_COLOR_MUTED);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 0, 0);
    s_metric[n].value = w_label(s_metric[n].root, "--", UI_FONT_SEMIBOLD(10), UI_COLOR_TEXT);
    lv_obj_align(s_metric[n].value, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}
static void w_hour_create(lv_obj_t *parent, size_t n)
{
    w_hour_t *c = &s_hours[n];
    c->root = w_card(parent, 92, 132);
    lv_obj_set_style_pad_all(c->root, 4, LV_PART_MAIN);

    c->time = w_label(c->root, "--", UI_FONT_SEMIBOLD(10), UI_COLOR_TEXT);
    lv_obj_set_size(c->time, lv_pct(100), 12);
    lv_label_set_long_mode(c->time, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(c->time, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(c->time, LV_ALIGN_TOP_MID, 0, 0);

    /* Keep the original full-size 32x32 weather-condition artwork. */
    c->icon = lv_image_create(c->root);
    lv_image_set_src(c->icon, &weather_twemoji_cloud);
    lv_obj_set_size(c->icon, 32, 32);
    lv_obj_align(c->icon, LV_ALIGN_TOP_MID, 0, 15);

    /* Rain probability and temperature share one compact row. */
    c->rain_chance = w_label(
        c->root, "--%", UI_FONT_SEMIBOLD(8), UI_COLOR_TEXT);
    lv_obj_set_size(c->rain_chance, 40, 11);
    lv_label_set_long_mode(c->rain_chance, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_align(c->rain_chance, LV_ALIGN_TOP_LEFT, 0, 47);

    c->temp = w_label(c->root, "--°C", UI_FONT_SEMIBOLD(8), UI_COLOR_TEXT);
    lv_obj_set_size(c->temp, 40, 11);
    lv_label_set_long_mode(c->temp, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(c->temp, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(c->temp, LV_ALIGN_TOP_RIGHT, 0, 47);

    /* No rule between the chance/temperature row and the rain bar. */
    c->rain_track = lv_obj_create(c->root);
    lv_obj_set_size(c->rain_track, lv_pct(100), 4);
    lv_obj_align(c->rain_track, LV_ALIGN_TOP_MID, 0, 62);
    lv_obj_set_style_bg_color(
        c->rain_track, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(c->rain_track, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(c->rain_track, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(c->rain_track, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(c->rain_track, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(c->rain_track, false);

    c->rain_bar = lv_obj_create(c->rain_track);
    lv_obj_set_size(c->rain_bar, lv_pct(0), 4);
    lv_obj_align(c->rain_bar, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_style_bg_color(c->rain_bar, lv_color_hex(0x4EB8ED), LV_PART_MAIN);
    lv_obj_set_style_bg_grad_color(c->rain_bar, lv_color_hex(0x76D8CB), LV_PART_MAIN);
    lv_obj_set_style_bg_grad_dir(c->rain_bar, LV_GRAD_DIR_HOR, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(c->rain_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(c->rain_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(c->rain_bar, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(c->rain_bar, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(c->rain_bar, false);

    /* Rain amount uses a muted descriptor and a theme-aware value. */
    c->rain_label = w_label(
        c->root, "Rain", UI_FONT_REGULAR(8), UI_COLOR_MUTED);
    lv_obj_set_size(c->rain_label, 38, 10);
    lv_label_set_long_mode(c->rain_label, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_align(c->rain_label, LV_ALIGN_TOP_LEFT, 0, 70);

    c->precipitation = w_label(
        c->root, "-- mm", UI_FONT_SEMIBOLD(8), UI_COLOR_TEXT);
    lv_obj_set_size(c->precipitation, 42, 10);
    lv_label_set_long_mode(c->precipitation, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(c->precipitation, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(c->precipitation, LV_ALIGN_TOP_RIGHT, 0, 70);

    c->details_rule = w_rule(c->root, lv_pct(100));
    lv_obj_align(c->details_rule, LV_ALIGN_TOP_MID, 0, 84);

    /* Cloud and humidity symbols share a left/right-aligned icon row. */
    c->cloud_icon = w_label(
        c->root, "\xEF\x85\x9C", custom_font_get_material_weather(), UI_COLOR_TEXT);
    lv_obj_set_size(c->cloud_icon, 24, 20);
    lv_label_set_long_mode(c->cloud_icon, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_align(c->cloud_icon, LV_ALIGN_TOP_LEFT, 0, 86);

    c->humidity_icon = w_label(
        c->root, "\xEF\x85\xA3", custom_font_get_material_humidity(),
        UI_COLOR_TEXT);
    lv_obj_set_size(c->humidity_icon, 24, 20);
    lv_label_set_long_mode(c->humidity_icon, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(c->humidity_icon, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(c->humidity_icon, LV_ALIGN_TOP_RIGHT, 0, 86);

    /* The percentages sit directly beneath their corresponding symbols. */
    c->cloud_cover = w_label(
        c->root, "--%", UI_FONT_REGULAR(8), UI_COLOR_MUTED);
    lv_obj_set_size(c->cloud_cover, 40, 10);
    lv_label_set_long_mode(c->cloud_cover, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_align(c->cloud_cover, LV_ALIGN_TOP_LEFT, 0, 108);

    c->humidity = w_label(
        c->root, "--% RH", UI_FONT_REGULAR(8), UI_COLOR_MUTED);
    lv_obj_set_size(c->humidity, 40, 10);
    lv_label_set_long_mode(c->humidity, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(c->humidity, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(c->humidity, LV_ALIGN_TOP_RIGHT, 0, 108);
}
static void w_day_create(lv_obj_t *parent, size_t n)
{
    w_day_t *c = &s_days[n];
    c->root = w_card(parent, 150, 178);

    c->date = w_label(c->root, "--", UI_FONT_SEMIBOLD(8), UI_COLOR_TEXT);
    lv_obj_set_width(c->date, 62);
    lv_obj_set_height(c->date, 12);
    lv_label_set_long_mode(c->date, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_align(c->date, LV_ALIGN_TOP_LEFT, 0, 0);

    c->type = w_label(c->root, "", UI_FONT_BOLD(8), UI_COLOR_MUTED);
    lv_obj_set_width(c->type, 76);
    lv_obj_set_height(c->type, 10);
    lv_label_set_long_mode(c->type, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(c->type, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(c->type, LV_ALIGN_TOP_RIGHT, 0, 1);

    c->energy_stage = lv_obj_create(c->root);
    lv_obj_set_size(c->energy_stage, lv_pct(100), 42);
    lv_obj_align(c->energy_stage, LV_ALIGN_TOP_MID, 0, 17);
    lv_obj_set_style_bg_opa(c->energy_stage, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(c->energy_stage, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(c->energy_stage, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(c->energy_stage, false);

    c->energy_bar = lv_obj_create(c->energy_stage);
    lv_obj_set_width(c->energy_bar, lv_pct(100));
    lv_obj_set_height(c->energy_bar, 24);
    lv_obj_align(c->energy_bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(c->energy_bar, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(c->energy_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(c->energy_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(c->energy_bar, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(c->energy_bar, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(c->energy_bar, 3, LV_PART_MAIN);
    lv_obj_set_scrollable(c->energy_bar, false);

    c->energy_label = w_label(c->energy_bar, "GROSS ENERGY",
                              UI_FONT_BOLD(8), 0xFFFFFF);
    lv_obj_set_width(c->energy_label, 80);
    lv_obj_set_height(c->energy_label, 12);
    lv_label_set_long_mode(c->energy_label, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_align(c->energy_label, LV_ALIGN_TOP_LEFT, 0, 0);
    c->energy_value = w_label(c->energy_bar, "-- kWh",
                              UI_FONT_BOLD(10), 0xFFFFFF);
    lv_obj_set_width(c->energy_value, 62);
    lv_obj_set_height(c->energy_value, 12);
    lv_label_set_long_mode(c->energy_value, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_align(c->energy_value, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(c->energy_value, LV_ALIGN_TOP_RIGHT, 0, 0);

    /* Mirror the web dashboard's top keyline beneath the energy block and
     * one rule beneath every metric row. */
    c->energy_rule = w_rule(c->root, lv_pct(100));
    lv_obj_align(c->energy_rule, LV_ALIGN_TOP_MID, 0, 60);

    c->metrics = lv_obj_create(c->root);
    /* Seven 15 px rows: 10 px data, 2 px breathing room, 1 px rule,
     * then 2 px breathing room before the next row. */
    lv_obj_set_size(c->metrics, lv_pct(100), 105);
    lv_obj_align(c->metrics, LV_ALIGN_TOP_LEFT, 0, 63);
    lv_obj_set_style_bg_opa(c->metrics, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(c->metrics, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(c->metrics, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(c->metrics, false);

    static const char *metric_names[W_DAY_METRICS] = {
        "PANEL GTI", "HORIZONTAL GHI", "GROSS ENERGY",
        "HIGH / LOW", "RAIN CHANCE", "RAIN TOTAL", "WIND"
    };

    for (size_t i = 0U; i < W_DAY_METRICS; ++i) {
        lv_obj_t *row = lv_obj_create(c->metrics);
        c->metric_rows[i] = row;
        lv_obj_set_size(row, lv_pct(100), 15);
        lv_obj_set_pos(row, 0, (lv_coord_t)(i * 15U));
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
        lv_obj_set_scrollable(row, false);

        /* Keep the divider the same full width as the energy keyline. */
        c->metric_rules[i] = w_rule(row, lv_pct(100));
        lv_obj_align(c->metric_rules[i], LV_ALIGN_TOP_MID, 0, 12);

        c->metric_labels[i] = w_label(
            row, metric_names[i], UI_FONT_SEMIBOLD(8), UI_COLOR_MUTED);
        lv_obj_set_size(c->metric_labels[i], 82, 10);
        lv_label_set_long_mode(c->metric_labels[i], LV_LABEL_LONG_MODE_CLIP);
        lv_obj_align(c->metric_labels[i], LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_set_style_text_color(
            c->metric_labels[i], ui_theme_get_color(UI_THEME_COLOR_MUTED),
            LV_PART_MAIN);

        c->metric_values[i] = w_label(
            row, "--", UI_FONT_REGULAR(8), UI_COLOR_TEXT);
        lv_obj_set_size(c->metric_values[i], 54, 10);
        lv_label_set_long_mode(c->metric_values[i], LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_style_text_align(
            c->metric_values[i], LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
        lv_obj_align(c->metric_values[i], LV_ALIGN_TOP_RIGHT, 0, 0);
        lv_obj_set_style_text_color(
            c->metric_values[i], ui_theme_get_color(UI_THEME_COLOR_TEXT),
            LV_PART_MAIN);
    }
}
static void w_refresh_event(lv_event_t *event)
{
    (void)event;
#if CONFIG_OPEN_METEO_WEATHER_ENABLE
    esp_err_t e = telemetry_weather_request_refresh();
    w_text(s_status, e == ESP_OK ? "Refresh requested" : "Set location in Web Dashboard first");
#else
    w_text(s_status, "Weather is disabled in this build");
#endif
}
static void w_current_create(lv_obj_t *parent)
{
    lv_obj_t *card = w_card(parent, lv_pct(100), 72);
    lv_obj_set_style_pad_all(card, 7, LV_PART_MAIN);
    s_current_icon = lv_image_create(card);
    lv_image_set_src(s_current_icon, &weather_twemoji_cloud);
    lv_obj_set_size(s_current_icon, 36, 36);
    lv_obj_align(s_current_icon, LV_ALIGN_LEFT_MID, 0, 0);
    s_current_temp = w_label(card, "--°C", UI_FONT_BOLD(24), UI_COLOR_TEXT);
    lv_obj_set_width(s_current_temp, 108);
    lv_obj_align(s_current_temp, LV_ALIGN_TOP_LEFT, 42, -2);
    s_current_condition = w_label(card, "Waiting for weather data", UI_FONT_SEMIBOLD(10), UI_COLOR_MUTED);
    lv_obj_set_width(s_current_condition, 170);
    lv_obj_align(s_current_condition, LV_ALIGN_LEFT_MID, 42, 8);
    s_location = w_label(card, "Location not configured", UI_FONT_REGULAR(8), UI_COLOR_MUTED);
    lv_obj_set_width(s_location, 170);
    lv_obj_align(s_location, LV_ALIGN_BOTTOM_LEFT, 42, 0);
    /* Keep refresh inside the current-conditions card, with clear space from text. */
    lv_obj_t *refresh = ui_button_create_cancelable(card);
    lv_obj_set_size(refresh, 25, 25);
    lv_obj_set_style_bg_opa(refresh, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(refresh, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(refresh, 0, LV_PART_MAIN);
    lv_obj_align(refresh, LV_ALIGN_RIGHT_MID, -2, 0);
    lv_obj_add_event_cb(refresh, w_refresh_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *refresh_icon = lv_label_create(refresh);
    lv_label_set_text(refresh_icon, LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_font(refresh_icon, UI_FONT_REGULAR(14), LV_PART_MAIN);
    lv_obj_set_style_text_color(refresh_icon, lv_color_hex(UI_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_center(refresh_icon);
}
static void w_chart_create(lv_obj_t *parent)
{
    lv_obj_t *card = w_card(parent, lv_pct(100), 132);
    lv_obj_t *title = w_label(card, "SOLAR RADIATION", UI_FONT_SEMIBOLD(10), UI_COLOR_TEXT);
    lv_obj_set_width(title, lv_pct(45));
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t *a = w_label(card, "GHI", UI_FONT_SEMIBOLD(8), UI_COLOR_ORANGE);
    lv_obj_set_width(a, 24); lv_obj_align(a, LV_ALIGN_TOP_RIGHT, -39, 0);
    lv_obj_t *b = w_label(card, "GTI", UI_FONT_SEMIBOLD(8), UI_COLOR_ACCENT);
    lv_obj_set_width(b, 24); lv_obj_align(b, LV_ALIGN_TOP_RIGHT, 0, 0);
    s_chart = lv_chart_create(card);
    lv_obj_set_size(s_chart, lv_pct(100), 96);
    lv_obj_align(s_chart, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    /* Clean line series without a marker dot at each hourly sample. */
    lv_obj_set_style_width(s_chart, 0, LV_PART_INDICATOR);
    lv_obj_set_style_height(s_chart, 0, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_chart, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(s_chart, 0, LV_PART_INDICATOR);
    lv_chart_set_point_count(s_chart, 24);
    lv_chart_set_axis_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
    lv_chart_set_div_line_count(s_chart, 3, 4);
    lv_obj_set_style_bg_color(s_chart, lv_color_hex(UI_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_chart, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_chart, 0, LV_PART_MAIN);
    lv_obj_set_style_line_color(s_chart, lv_color_hex(UI_COLOR_GRID), LV_PART_MAIN);
    lv_obj_set_style_line_opa(s_chart, LV_OPA_50, LV_PART_MAIN);
    s_ghi = lv_chart_add_series(s_chart, lv_color_hex(UI_COLOR_ORANGE), LV_CHART_AXIS_PRIMARY_Y);
    s_gti = lv_chart_add_series(s_chart, lv_color_hex(UI_COLOR_ACCENT), LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_set_all_values(s_chart, s_ghi, LV_CHART_POINT_NONE);
    lv_chart_set_all_values(s_chart, s_gti, LV_CHART_POINT_NONE);
    s_chart_empty = w_label(card, "Solar forecast will appear here", UI_FONT_REGULAR(8), UI_COLOR_MUTED);
    lv_obj_set_style_text_align(s_chart_empty, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(s_chart_empty, LV_ALIGN_CENTER, 0, 9);
}

lv_obj_t *weather_screen_create(lv_obj_t *parent)
{
    if (parent == NULL) return NULL;
    lv_obj_t *page = ui_page_create(parent);
    if (page == NULL) return NULL;
    s_dot = ui_page_add_header(
        page, ui_language_translate_text("Weather"),
        ui_language_translate_text("Open-Meteo | local forecast and solar outlook"),
        UI_DEVICE_SOURCE_NONE);
    s_status = w_label(page, "Waiting for weather service", UI_FONT_REGULAR(8), UI_COLOR_MUTED);
    w_current_create(page);
    w_section(page, "TODAY AT YOUR SITE", "Swipe for more");
    lv_obj_t *metrics = w_strip(page, 56);
    const char *names[W_METRICS] = {"HIGH","LOW","RAIN CHANCE","WIND MAX","HUMIDITY","SUNRISE","SUNSET","PV ESTIMATE"};
    for (size_t i=0; i<W_METRICS; ++i) {
        w_metric_create(metrics, i, names[i]);
        if ((i & 3U) == 3U) vTaskDelay(1);
    }
    w_section(page, "NEXT 24 HOURS", "Swipe horizontally");
    lv_obj_t *hours = w_strip(page, 138);
    for (size_t i=0; i<W_HOUR_CARDS; ++i) {
        w_hour_create(hours, i);
        if ((i & 3U) == 3U) vTaskDelay(1);
    }
    w_chart_create(page);
    w_section(page, "15-DAY OUTLOOK", "7 past | today | 7 ahead");
    lv_obj_t *days = w_strip(page, 183);
    for (size_t i=0; i<W_DAY_CARDS; ++i) {
        w_day_create(days, i);
        if ((i & 3U) == 3U) vTaskDelay(1);
    }
    lv_obj_t *note = w_label(page, "Past days are archived forecasts, not observed measurements. PV is an estimate, not measured battery energy.", UI_FONT_REGULAR(8), UI_COLOR_MUTED);
    lv_obj_set_height(note, 24);
    s_created = true;
#if !CONFIG_OPEN_METEO_WEATHER_ENABLE
    w_text(s_status, "Weather is disabled in this build");
#endif
    return page;
}

void weather_screen_set_data(const telemetry_weather_snapshot_t *d)
{
    if (!s_created || d == NULL) return;
    if (!d->configured) {
        w_text(s_status, "Set coordinates and timezone in Web Dashboard");
        ui_page_set_header_status_dot(s_dot, UI_DEVICE_STATUS_MUTED);
    } else if (d->fetching && !d->available) {
        w_text(s_status, "Fetching weather forecast");
        ui_page_set_header_status_dot(s_dot, UI_DEVICE_STATUS_BLUE);
    } else if (!d->available) {
        w_text(s_status, d->last_error[0] ? d->last_error : "Weather data unavailable");
        ui_page_set_header_status_dot(s_dot, UI_DEVICE_STATUS_RED);
    } else {
        char st[64];
        if (d->updated_age_seconds < 60) snprintf(st,sizeof(st),"Updated just now%s",d->cache_restored?" | cached":"");
        else snprintf(st,sizeof(st),"Updated %llu min ago%s",(unsigned long long)(d->updated_age_seconds/60U),d->cache_restored?" | cached":"");
        w_text(s_status, st);
        ui_page_set_header_status_dot(s_dot, UI_DEVICE_STATUS_GREEN);
    }
    char value[32], location[100];
    if (d->configured) snprintf(location,sizeof(location),"%.3f, %.3f | %s",d->latitude,d->longitude,d->timezone);
    else strlcpy(location,"Configure location in Web Dashboard",sizeof(location));
    w_text(s_location, location);
    if (d->available && d->current_valid) {
        if (isfinite(d->current.temperature_c)) snprintf(value,sizeof(value),"%.1f°C",d->current.temperature_c);
        else strlcpy(value,"--°C",sizeof(value));
        w_text(s_current_temp,value);
        w_text(s_current_condition,w_condition(d->current.weather_code));
        lv_image_set_src(s_current_icon,w_icon(d->current.weather_code,d->current.is_day,d->current.time));
    } else {
        w_text(s_current_temp,"--°C");
        w_text(s_current_condition,d->fetching?"Updating conditions":(d->configured?"No current conditions":"Weather not configured"));
        lv_image_set_src(s_current_icon,&weather_twemoji_cloud);
    }
    const telemetry_weather_day_t *today=NULL;
    for(size_t i=0;i<d->daily_count;i++) {
        if(d->current_valid && strncmp(d->daily[i].date,d->current.time,10)==0) { today=&d->daily[i]; break; }
    }
    if(today && isfinite(today->temperature_max_c)) snprintf(value,sizeof(value),"%.0f°C",today->temperature_max_c); else strlcpy(value,"--",sizeof(value)); w_text(s_metric[0].value,value);
    if(today && isfinite(today->temperature_min_c)) snprintf(value,sizeof(value),"%.0f°C",today->temperature_min_c); else strlcpy(value,"--",sizeof(value)); w_text(s_metric[1].value,value);
    if(today && isfinite(today->precipitation_probability_max)) snprintf(value,sizeof(value),"%.0f%%",today->precipitation_probability_max); else strlcpy(value,"--",sizeof(value)); w_text(s_metric[2].value,value);
    if(today && isfinite(today->wind_speed_max_kmh)) snprintf(value,sizeof(value),"%.0f km/h",today->wind_speed_max_kmh); else strlcpy(value,"--",sizeof(value)); w_text(s_metric[3].value,value);
    if(today && isfinite(today->relative_humidity_mean_percent)) snprintf(value,sizeof(value),"%.0f%%",today->relative_humidity_mean_percent); else strlcpy(value,"--",sizeof(value)); w_text(s_metric[4].value,value);
    if(today && strlen(today->sunrise)>=16) snprintf(value,sizeof(value),"%.5s",today->sunrise+11); else strlcpy(value,"--",sizeof(value)); w_text(s_metric[5].value,value);
    if(today && strlen(today->sunset)>=16) snprintf(value,sizeof(value),"%.5s",today->sunset+11); else strlcpy(value,"--",sizeof(value)); w_text(s_metric[6].value,value);
    if(today && isfinite(today->pv_estimate_kwh)) snprintf(value,sizeof(value),"%.2f kWh",today->pv_estimate_kwh); else strlcpy(value,"--",sizeof(value)); w_text(s_metric[7].value,value);

    for (size_t i = 0U; i < W_HOUR_CARDS; ++i) {
        w_hour_t *c = &s_hours[i];
        const bool show = i < d->hourly_count && d->hourly[i].valid;
        lv_obj_set_hidden(c->root, false);
        if (!show) {
            w_text(c->time, "--");
            w_text(c->rain_chance, "--%");
            w_text(c->temp, "--°C");
            w_text(c->precipitation, "-- mm");
            w_text(c->cloud_cover, "--%");
            w_text(c->humidity, "--% RH");
            lv_obj_set_width(c->rain_bar, lv_pct(0));
            lv_obj_set_style_text_color(
                c->rain_chance, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                LV_PART_MAIN);
            lv_obj_set_style_text_color(
                c->temp, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
            lv_image_set_src(c->icon, &weather_twemoji_cloud);
            continue;
        }

        const telemetry_weather_hour_t *h = &d->hourly[i];
        snprintf(value, sizeof(value), "%.2s:00", h->time + 11);
        w_text(c->time, value);

        if (isfinite(h->temperature_c))
            snprintf(value, sizeof(value), "%.0f°C", h->temperature_c);
        else
            strlcpy(value, "--°C", sizeof(value));
        w_text(c->temp, value);
        if (isfinite(h->temperature_c)) {
            /* Fade from the active theme text color at <=24 C to orange at >=30 C. */
            const float heat = fminf(1.0f, fmaxf(0.0f,
                (h->temperature_c - 24.0f) / 6.0f));
            const uint8_t mix = (uint8_t)lroundf(heat * 255.0f);
            const lv_color_t temperature_color = lv_color_mix(
                lv_color_hex(UI_COLOR_ORANGE),
                ui_theme_get_color(UI_THEME_COLOR_TEXT), mix);
            lv_obj_set_style_text_color(
                c->temp, temperature_color, LV_PART_MAIN);
        } else {
            lv_obj_set_style_text_color(
                c->temp, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
        }

        if (isfinite(h->precipitation_probability)) {
            const float chance = fminf(100.0f,
                fmaxf(0.0f, h->precipitation_probability));
            const int32_t chance_percent = (int32_t)lroundf(chance);
            snprintf(value, sizeof(value), "%ld%%", (long)chance_percent);
            w_text(c->rain_chance, value);
            const uint8_t mix =
                (uint8_t)lroundf(chance * 255.0f / 100.0f);
            /* lv_color_mix() weights its first argument by 'mix'. */
            const lv_color_t chance_color = lv_color_mix(
                ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                ui_theme_get_color(UI_THEME_COLOR_TEXT), mix);
            lv_obj_set_style_text_color(
                c->rain_chance, chance_color, LV_PART_MAIN);
            lv_obj_set_width(c->rain_bar, lv_pct(chance_percent));
        } else {
            w_text(c->rain_chance, "--%");
            lv_obj_set_style_text_color(
                c->rain_chance, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                LV_PART_MAIN);
            lv_obj_set_width(c->rain_bar, lv_pct(0));
        }

        if (isfinite(h->rain_mm))
            snprintf(value, sizeof(value), "%.1f mm", h->rain_mm);
        else
            strlcpy(value, "-- mm", sizeof(value));
        w_text(c->precipitation, value);

        if (isfinite(h->cloud_cover_percent))
            snprintf(value, sizeof(value), "%.0f%%", h->cloud_cover_percent);
        else
            strlcpy(value, "--%", sizeof(value));
        w_text(c->cloud_cover, value);

        if (isfinite(h->relative_humidity_percent))
            snprintf(value, sizeof(value), "%.0f%% RH",
                     h->relative_humidity_percent);
        else
            strlcpy(value, "--% RH", sizeof(value));
        w_text(c->humidity, value);

        lv_image_set_src(c->icon, w_icon(h->weather_code, h->is_day, h->time));
    }
    int32_t max=100; bool solar=false;
    lv_chart_set_all_values(s_chart,s_ghi,LV_CHART_POINT_NONE);
    lv_chart_set_all_values(s_chart,s_gti,LV_CHART_POINT_NONE);
    for(size_t i=0;i<24;i++) {
        if(!d->today_solar_valid[i]) continue;
        if(isfinite(d->today_ghi_w_m2[i])) { int32_t v=(int32_t)fmaxf(0,d->today_ghi_w_m2[i]); lv_chart_set_series_value_by_id(s_chart,s_ghi,(uint32_t)i,v); if(v>max)max=v; solar=true; }
        if(isfinite(d->today_gti_w_m2[i])) { int32_t v=(int32_t)fmaxf(0,d->today_gti_w_m2[i]); lv_chart_set_series_value_by_id(s_chart,s_gti,(uint32_t)i,v); if(v>max)max=v; solar=true; }
    }
    int32_t range=((max+99)/100)*100; if(range<100)range=100;
    lv_chart_set_axis_range(s_chart,LV_CHART_AXIS_PRIMARY_Y,0,range);
    lv_chart_refresh(s_chart); lv_obj_set_hidden(s_chart_empty,solar);
    float max_gross_energy = 0.0f;
    for (size_t i = 0; i < d->daily_count && i < W_DAY_CARDS; ++i) {
        const float energy = d->daily[i].pv_estimate_kwh;
        if (isfinite(energy) && energy >= 0.0f && energy > max_gross_energy)
            max_gross_energy = energy;
    }

    for (size_t i = 0; i < W_DAY_CARDS; ++i) {
        w_day_t *c = &s_days[i];
        if (i >= d->daily_count || !d->daily[i].valid) {
            lv_obj_set_hidden(c->root, true);
            continue;
        }
        lv_obj_set_hidden(c->root, false);
        const telemetry_weather_day_t *day = &d->daily[i];
        const bool is_today = d->current_valid &&
                              strncmp(day->date, d->current.time, 10) == 0;
        const bool is_history = d->current_valid
            ? strncmp(day->date, d->current.time, 10) < 0
            : i < 7U;
        w_text(c->date, day->date + 5);
        w_text(c->type, is_today ? "TODAY" : (is_history ? "PREVIOUS" : "FORECAST"));
        const lv_color_t today_green =
            ui_theme_get_color(UI_THEME_COLOR_BRIGHT_GREEN);
        lv_obj_set_style_text_color(c->type,
            is_today ? today_green :
                lv_color_hex(is_history ? UI_COLOR_MUTED : UI_COLOR_ACCENT),
            LV_PART_MAIN);
        lv_obj_set_style_border_color(c->root,
            is_today ? today_green :
                ui_theme_get_color(UI_THEME_COLOR_BORDER),
            LV_PART_MAIN);

        const bool energy_valid = isfinite(day->pv_estimate_kwh) &&
                                  day->pv_estimate_kwh >= 0.0f;
        const float ratio = (energy_valid && max_gross_energy > 0.0f)
            ? fminf(1.0f, day->pv_estimate_kwh / max_gross_energy) : 0.0f;
        const int32_t bar_height = 22 + (int32_t)lroundf(ratio * 19.0f);
        const lv_color_t bar_color = energy_valid
            ? lv_color_hsv_to_rgb((uint16_t)(8.0f + ratio * 112.0f), 78, 82)
            : lv_color_hex(UI_COLOR_MUTED);
        lv_obj_set_height(c->energy_bar, bar_height);
        lv_obj_set_style_bg_color(c->energy_bar, bar_color, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(c->energy_bar, LV_OPA_COVER, LV_PART_MAIN);
        if (energy_valid) snprintf(value, sizeof(value), "%.2f kWh", day->pv_estimate_kwh);
        else strlcpy(value, "-- kWh", sizeof(value));
        w_text(c->energy_value, value);

        char gti_text[24], ghi_text[24], gross_text[20];
        char temp_text[24], rain_chance_text[12], rain_total_text[16], wind_text[16];
        if (isfinite(day->gti_exposure_kwh_m2))
            snprintf(gti_text, sizeof(gti_text), "%.2f kWh/m2", day->gti_exposure_kwh_m2);
        else strlcpy(gti_text, "--", sizeof(gti_text));
        if (isfinite(day->ghi_exposure_kwh_m2))
            snprintf(ghi_text, sizeof(ghi_text), "%.2f kWh/m2", day->ghi_exposure_kwh_m2);
        else strlcpy(ghi_text, "--", sizeof(ghi_text));
        if (energy_valid) snprintf(gross_text, sizeof(gross_text), "%.2f kWh", day->pv_estimate_kwh);
        else strlcpy(gross_text, "--", sizeof(gross_text));
        if (isfinite(day->temperature_max_c) && isfinite(day->temperature_min_c))
            snprintf(temp_text, sizeof(temp_text), "%.0f° / %.0f°C",
                     day->temperature_max_c, day->temperature_min_c);
        else strlcpy(temp_text, "-- / --", sizeof(temp_text));
        if (isfinite(day->precipitation_probability_max))
            snprintf(rain_chance_text, sizeof(rain_chance_text), "%.0f%%",
                     day->precipitation_probability_max);
        else strlcpy(rain_chance_text, "--", sizeof(rain_chance_text));
        if (isfinite(day->precipitation_sum_mm))
            snprintf(rain_total_text, sizeof(rain_total_text), "%.1f mm",
                     day->precipitation_sum_mm);
        else strlcpy(rain_total_text, "--", sizeof(rain_total_text));
        if (isfinite(day->wind_speed_max_kmh))
            snprintf(wind_text, sizeof(wind_text), "%.0f km/h", day->wind_speed_max_kmh);
        else strlcpy(wind_text, "--", sizeof(wind_text));
        const char *metric_values[W_DAY_METRICS] = {
            gti_text, ghi_text, gross_text, temp_text,
            rain_chance_text, rain_total_text, wind_text
        };
        for (size_t metric = 0U; metric < W_DAY_METRICS; ++metric) {
            w_text(c->metric_values[metric], metric_values[metric]);
            lv_obj_set_style_text_color(
                c->metric_labels[metric],
                ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
            lv_obj_set_style_text_color(
                c->metric_values[metric],
                ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
            lv_obj_set_style_bg_color(
                c->metric_rules[metric],
                ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
        }
    }
}
