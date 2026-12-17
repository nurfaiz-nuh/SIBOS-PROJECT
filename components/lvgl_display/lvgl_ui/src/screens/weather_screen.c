#include "screens/weather_screen.h"
#include "widgets/ui_components.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_language.h"
#include "project_config.h"
#include "widgets/weather_twemoji.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#ifndef CONFIG_OPEN_METEO_WEATHER_ENABLE
#define CONFIG_OPEN_METEO_WEATHER_ENABLE 0
#endif

#define W_METRICS 8
#define W_HOUR_CARDS 24
#define W_DAY_CARDS 15
#define W_DAY_METRICS 7
#define W_CHART_RANGE_COUNT 3U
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
#define W_CHART_SERIES 7U
#define W_CHART_POINTS TELEMETRY_WEATHER_CHART_HOURS
static lv_obj_t *s_current_condition, *s_location;
static lv_obj_t *s_chart_viewport, *s_chart, *s_chart_empty;
static lv_obj_t *s_chart_today_marker;
static lv_obj_t *s_chart_toggle[W_CHART_SERIES];
static lv_obj_t *s_chart_toggle_label[W_CHART_SERIES];
static lv_obj_t *s_chart_day_label[W_CHART_RANGE_COUNT];
static lv_chart_series_t *s_chart_series[W_CHART_SERIES];
/* Seven series x 744 hourly points are kept in PSRAM, not scarce internal SRAM. */
static EXT_RAM_BSS_ATTR int32_t s_chart_values[W_CHART_SERIES][W_CHART_POINTS];
static char s_chart_dates[TELEMETRY_WEATHER_DAILY_COUNT][11];
static size_t s_chart_today_index;
static uint8_t s_chart_window = 1U;
static bool s_chart_snap_animating;
static lv_point_t s_chart_touch_start;
static bool s_chart_touch_active;
static const char *const s_chart_metric_names[W_CHART_SERIES] = {
    "GTI", "GHI", "TEMP", "WIND", "RH", "RAIN%", "PRECIP"
};
static const uint32_t s_chart_metric_colors[W_CHART_SERIES] = {
    0xA855F7, /* GTI: purple */
    0xEC4899, /* GHI: pink */
    0xEF4444, /* Temperature: red */
    0xF97316, /* Wind speed: orange */
    0xCA8A04, /* Humidity: yellow/brown */
    0x22C55E, /* Rain chance: green */
    0x3B82F6  /* Precipitation: blue */
};
static bool s_chart_visible[W_CHART_SERIES] = {
    true, true, true, true, true, true, true
};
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
    lv_obj_set_width(a, lv_pct(hint != NULL ? 52 : 100));
    lv_obj_align(a, LV_ALIGN_LEFT_MID, 0, 0);
    if (hint) {
        lv_obj_t *b = w_label(row, hint, UI_FONT_REGULAR(8), UI_COLOR_MUTED);
        lv_obj_set_width(b, lv_pct(48));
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

#if SIBOS_CFG_LVGL_UI_ICON_GLYPH_TEST_MODE
typedef struct {
    int weather_code;
    bool is_day;
    const char *time;
} w_glyph_test_item_t;

static const w_glyph_test_item_t s_glyph_test_items[] = {
    {0, true,  "2026-01-01T12:00"}, /* sun */
    {0, false, "2026-01-01T23:00"}, /* moon */
    {0, true,  "2026-01-01T05:00"}, /* sunrise */
    {0, true,  "2026-01-01T17:00"}, /* sunset */
    {2, true,  "2026-01-01T12:00"}, /* partly cloudy */
    {3, true,  "2026-01-01T12:00"}, /* cloud */
    {45, true, "2026-01-01T12:00"}, /* fog */
    {51, true, "2026-01-01T12:00"}, /* drizzle */
    {65, true, "2026-01-01T12:00"}, /* rain */
    {71, true, "2026-01-01T12:00"}, /* snow */
    {95, true, "2026-01-01T12:00"}  /* thunderstorm */
};
static size_t s_glyph_test_step;

static void w_glyph_test_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    const size_t item_count =
        sizeof(s_glyph_test_items) / sizeof(s_glyph_test_items[0]);
    const size_t step = s_glyph_test_step++;

    const w_glyph_test_item_t *current =
        &s_glyph_test_items[step % item_count];
    w_text(s_current_condition, w_condition(current->weather_code));
    lv_image_set_src(
        s_current_icon,
        w_icon(current->weather_code, current->is_day, current->time));

    /* Spread the full glyph set across the 24 hourly cards, then advance
     * the sequence once per second so every asset can be inspected. */
    for (size_t index = 0U; index < W_HOUR_CARDS; ++index) {
        const w_glyph_test_item_t *item =
            &s_glyph_test_items[(step + index) % item_count];
        lv_image_set_src(
            s_hours[index].icon,
            w_icon(item->weather_code, item->is_day, item->time));
    }
}
#endif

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
            row, metric_names[i], UI_FONT_BOLD(8), UI_COLOR_MUTED);
        lv_obj_set_size(c->metric_labels[i], 82, 10);
        lv_label_set_long_mode(c->metric_labels[i], LV_LABEL_LONG_MODE_CLIP);
        lv_obj_align(c->metric_labels[i], LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_set_style_text_color(
            c->metric_labels[i], ui_theme_get_color(UI_THEME_COLOR_MUTED),
            LV_PART_MAIN);

        c->metric_values[i] = w_label(
            row, "--", UI_FONT_SEMIBOLD(8), UI_COLOR_TEXT);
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
static int32_t w_chart_normalize(float value, float minimum, float maximum)
{
    if (!isfinite(value)) return LV_CHART_POINT_NONE;
    value = fminf(maximum, fmaxf(minimum, value));

    /*
     * Keep each series slightly inside the chart's 0..1000 axis range.
     * In particular, zero precipitation should sit above the bottom plot
     * edge instead of disappearing into the axis/grid boundary.
     */
    const float chart_inset = 40.0f;
    const float chart_span = 920.0f;
    return (int32_t)lroundf(
        chart_inset + (value - minimum) * chart_span /
                          (maximum - minimum));
}

static void w_chart_toggle_style(size_t index)
{
    if (index >= W_CHART_SERIES || s_chart_toggle[index] == NULL ||
        s_chart_toggle_label[index] == NULL) {
        return;
    }

    const lv_color_t series_color =
        lv_color_hex(s_chart_metric_colors[index]);
    const bool selected = s_chart_visible[index];
    lv_obj_set_style_bg_color(
        s_chart_toggle[index], series_color, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(
        s_chart_toggle[index],
        selected ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(
        s_chart_toggle[index], series_color, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_chart_toggle[index], 1, LV_PART_MAIN);
    lv_obj_set_style_text_color(
        s_chart_toggle_label[index],
        selected ? ui_theme_get_color(UI_THEME_COLOR_CARD) : series_color,
        LV_PART_MAIN);
}

static void w_chart_toggle_event(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    const size_t index = (size_t)(uintptr_t)lv_event_get_user_data(event);
    if (index >= W_CHART_SERIES || s_chart == NULL ||
        s_chart_series[index] == NULL) {
        return;
    }

    s_chart_visible[index] = !s_chart_visible[index];
    lv_chart_hide_series(s_chart, s_chart_series[index],
                         !s_chart_visible[index]);
    w_chart_toggle_style(index);
    lv_chart_refresh(s_chart);
}

static const int8_t s_chart_start_day_offset[W_CHART_RANGE_COUNT] = {
    -15, -7, 0
};
static const int8_t s_chart_end_day_offset[W_CHART_RANGE_COUNT] = {
    0, 7, 15
};

/* Every snap window is 15 calendar days wide: 15 x 24 hourly samples. */
#define W_CHART_WINDOW_HOURS (15U * 24U)

static void w_chart_refresh_day_labels(void)
{
    if (s_chart_window >= W_CHART_RANGE_COUNT) return;

    const int32_t start_offset = s_chart_start_day_offset[s_chart_window];
    const int32_t end_offset = s_chart_end_day_offset[s_chart_window];
    const int32_t label_offsets[W_CHART_RANGE_COUNT] = {
        start_offset, (start_offset + end_offset) / 2, end_offset
    };

    for (size_t label = 0U; label < W_CHART_RANGE_COUNT; ++label) {
        char value[8] = "--/--";
        const int32_t daily_index = s_chart_today_index == (size_t)-1
            ? -1 : (int32_t)s_chart_today_index + label_offsets[label];
        const bool date_valid = daily_index >= 0 &&
            daily_index < (int32_t)TELEMETRY_WEATHER_DAILY_COUNT &&
            s_chart_dates[daily_index][0] != '\0';
        if (date_valid) {
            const char *date = s_chart_dates[daily_index];
            (void)snprintf(value, sizeof(value), "%.2s/%.2s",
                           date + 5, date + 8);
        }
        w_text(s_chart_day_label[label], value);
        if (s_chart_day_label[label] != NULL) {
            lv_obj_set_style_text_color(
                s_chart_day_label[label],
                date_valid && label_offsets[label] == 0
                    ? ui_theme_get_color(UI_THEME_COLOR_BRIGHT_GREEN)
                    : ui_theme_get_color(UI_THEME_COLOR_MUTED),
                LV_PART_MAIN);
        }
    }
}

static void w_chart_update_day_labels(
    const telemetry_weather_snapshot_t *data, size_t today_index)
{
    memset(s_chart_dates, 0, sizeof(s_chart_dates));
    s_chart_today_index = (data != NULL && today_index < data->daily_count)
        ? today_index : (size_t)-1;
    if (data != NULL) {
        const size_t count = data->daily_count < TELEMETRY_WEATHER_DAILY_COUNT
            ? data->daily_count : TELEMETRY_WEATHER_DAILY_COUNT;
        for (size_t i = 0U; i < count; ++i) {
            strlcpy(s_chart_dates[i], data->daily[i].date,
                    sizeof(s_chart_dates[i]));
        }
    }
    w_chart_refresh_day_labels();
}

/*
 * Keep one fixed-width 31-day timeline.  The viewport is sized to show
 * exactly 15 x 24 hourly samples at each of the three snap positions.
 */
static lv_coord_t w_chart_width_for_viewport(lv_coord_t viewport_width)
{
    if (viewport_width <= 0) return 0;

    const int32_t chart_intervals = (int32_t)W_CHART_POINTS - 1;
    const int32_t window_intervals = (int32_t)W_CHART_WINDOW_HOURS - 1;
    if (window_intervals <= 0) return 0;

    return (lv_coord_t)(
        ((int32_t)viewport_width * chart_intervals +
         window_intervals / 2) / window_intervals);
}

static int32_t w_chart_scroll_for_window(uint8_t window)
{
    if (window >= W_CHART_RANGE_COUNT || s_chart == NULL ||
        s_chart_series[0] == NULL) {
        return 0;
    }

    const uint32_t start_point =
        (uint32_t)((int32_t)s_chart_start_day_offset[window] + 15) * 24U;
    lv_point_t point = {0, 0};
    lv_chart_get_point_pos_by_id(
        s_chart, s_chart_series[0], start_point, &point);

    /*
     * The chart is aligned at x=0 inside the viewport, so point.x is already
     * the stable content coordinate needed by lv_obj_scroll_to_x().
     */
    return point.x;
}

static void w_chart_update_today_marker(void);

static void w_chart_scroll_animation_exec(void *var, int32_t value)
{
    lv_obj_t *viewport = (lv_obj_t *)var;
    if (viewport != NULL && viewport == s_chart_viewport) {
        lv_obj_scroll_to_x(viewport, value, LV_ANIM_OFF);
        w_chart_update_today_marker();
    }
}

static void w_chart_scroll_animation_deleted(lv_anim_t *animation)
{
    (void)animation;
    s_chart_snap_animating = false;
}

static void w_chart_update_today_marker(void)
{
    if (s_chart_today_marker == NULL || s_chart == NULL ||
        s_chart_viewport == NULL || s_chart_series[0] == NULL) {
        return;
    }

    /*
     * Mark the centre of today's 24-hour block.  The default range contains
     * seven full days before today, today itself, and seven full days after.
     * Modify the x in "(15U * 24U) + xU" to change the green mark location.
     */
    const uint32_t today_point = (15U * 24U) + 0U;
    lv_point_t point = {0, 0};
    lv_chart_get_point_pos_by_id(
        s_chart, s_chart_series[0], today_point, &point);

    /*
     * The marker shares the viewport as a child with the chart.  Keep its
     * position in the viewport's content coordinates; LVGL applies the
     * viewport scroll offset to both children automatically.
     */
    const int32_t marker_content_x = point.x;
    const int32_t marker_view_x =
        marker_content_x - lv_obj_get_scroll_x(s_chart_viewport);
    const bool visible = marker_view_x >= 0 &&
        marker_view_x < lv_obj_get_width(s_chart_viewport);

    lv_obj_set_hidden(s_chart_today_marker, !visible);
    if (visible) {
        lv_obj_set_pos(s_chart_today_marker, marker_content_x - 1, 8);
    }
}

static void w_chart_set_window(uint8_t window, lv_anim_enable_t animate)
{
    if (window >= W_CHART_RANGE_COUNT || s_chart_viewport == NULL ||
        s_chart == NULL) {
        return;
    }

    lv_anim_delete(s_chart_viewport, w_chart_scroll_animation_exec);
    s_chart_snap_animating = false;
    s_chart_touch_active = false;

    const lv_coord_t viewport_width =
        lv_obj_get_content_width(s_chart_viewport);
    const lv_coord_t chart_width =
        w_chart_width_for_viewport(viewport_width);
    if (chart_width <= 0) return;

    s_chart_window = window;
    if (lv_obj_get_width(s_chart) != chart_width) {
        lv_obj_set_width(s_chart, chart_width);
    }
    lv_obj_update_layout(s_chart_viewport);

    const int32_t target_x = w_chart_scroll_for_window(window);
    const int32_t current_x = lv_obj_get_scroll_x(s_chart_viewport);

    if (animate == LV_ANIM_ON && current_x != target_x) {
        lv_anim_t animation;
        lv_anim_init(&animation);
        lv_anim_set_var(&animation, s_chart_viewport);
        lv_anim_set_exec_cb(&animation, w_chart_scroll_animation_exec);
        lv_anim_set_deleted_cb(
            &animation, w_chart_scroll_animation_deleted);
        lv_anim_set_values(&animation, current_x, target_x);
        lv_anim_set_duration(&animation, 320U);
        lv_anim_set_path_cb(&animation, lv_anim_path_ease_in_out);
        s_chart_snap_animating = true;
        lv_anim_start(&animation);
    } else {
        lv_obj_scroll_to_x(s_chart_viewport, target_x, LV_ANIM_OFF);
    }

    w_chart_refresh_day_labels();
    w_chart_update_today_marker();
}

static void w_chart_touch_event(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);

    if (code == LV_EVENT_PRESSED) {
        lv_indev_t *indev = lv_event_get_indev(event);
        s_chart_touch_active = false;
        if (s_chart_snap_animating || indev == NULL) return;

        lv_indev_get_point(indev, &s_chart_touch_start);
        s_chart_touch_active = true;
        return;
    }

    if (code != LV_EVENT_RELEASED || !s_chart_touch_active) return;
    s_chart_touch_active = false;

    lv_indev_t *indev = lv_event_get_indev(event);
    if (indev == NULL || s_chart_snap_animating) return;

    lv_point_t touch_end = {0, 0};
    lv_indev_get_point(indev, &touch_end);

    const int32_t dx = touch_end.x - s_chart_touch_start.x;
    const int32_t dy = touch_end.y - s_chart_touch_start.y;
    const int32_t abs_dx = dx < 0 ? -dx : dx;
    const int32_t abs_dy = dy < 0 ? -dy : dy;

    /* Ignore taps and vertical movement so the page can still scroll. */
    if (abs_dx < 28 || abs_dx <= abs_dy) return;

    uint8_t next_window = s_chart_window;
    if (dx < 0 && next_window + 1U < W_CHART_RANGE_COUNT) {
        ++next_window;
    } else if (dx > 0 && next_window > 0U) {
        --next_window;
    } else {
        return;
    }

    /* A horizontal swipe selects one adjacent preset; it never drags the
     * plot itself.  The viewport transitions over a fixed 320 ms. */
    w_chart_set_window(next_window, LV_ANIM_ON);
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
    lv_obj_set_style_shadow_width(refresh, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(refresh, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(refresh, 0,
                                  LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_shadow_opa(refresh, LV_OPA_TRANSP,
                                 LV_PART_MAIN | LV_STATE_PRESSED);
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
    lv_obj_t *card = w_card(parent, lv_pct(100), 160);
    lv_obj_t *title = w_label(
        card, "30-DAY WEATHER", UI_FONT_SEMIBOLD(10), UI_COLOR_TEXT);
    lv_obj_set_width(title, lv_pct(48));
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *scale_note = w_label(
        card, "Per-metric normalized scale", UI_FONT_REGULAR(7), UI_COLOR_MUTED);
    lv_obj_set_width(scale_note, lv_pct(52));
    lv_obj_set_style_text_align(
        scale_note, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(scale_note, LV_ALIGN_TOP_RIGHT, 0, 1);

    lv_obj_t *controls = lv_obj_create(card);
    /* Add a little breathing room above and below the 18 px selector buttons. */
    lv_obj_set_size(controls, lv_pct(100), 24);
    lv_obj_align(controls, LV_ALIGN_TOP_LEFT, 0, 12);
    lv_obj_set_style_bg_opa(controls, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(controls, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(controls, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_top(controls, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(controls, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_column(controls, 4, LV_PART_MAIN);
    lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        controls, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
        LV_FLEX_ALIGN_CENTER);
    /* Match the other weather strips: swipe horizontally, no scrollbar. */
    lv_obj_set_scrollable(controls, true);
    lv_obj_set_scroll_dir(controls, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(controls, LV_SCROLLBAR_MODE_OFF);

    for (size_t i = 0U; i < W_CHART_SERIES; ++i) {
        s_chart_visible[i] = true;
        s_chart_toggle[i] = lv_button_create(controls);
        lv_obj_set_size(s_chart_toggle[i], 42, 18);
        lv_obj_set_style_pad_all(s_chart_toggle[i], 2, LV_PART_MAIN);
        lv_obj_set_style_radius(s_chart_toggle[i], 4, LV_PART_MAIN);
        lv_obj_add_event_cb(
            s_chart_toggle[i], w_chart_toggle_event, LV_EVENT_CLICKED,
            (void *)(uintptr_t)i);

        s_chart_toggle_label[i] = lv_label_create(s_chart_toggle[i]);
        lv_label_set_text(s_chart_toggle_label[i], s_chart_metric_names[i]);
        lv_obj_set_style_text_font(
            s_chart_toggle_label[i], UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
        lv_obj_center(s_chart_toggle_label[i]);
        w_chart_toggle_style(i);
    }

    /*
     * LVGL charts do not pan their plot independently. Put the entire chart
     * in a clipped horizontal viewport instead; the three snap positions
     * expose exactly the requested date windows.
     */
    s_chart_viewport = lv_obj_create(card);
    lv_obj_set_size(s_chart_viewport, lv_pct(100), 92);
    lv_obj_align(s_chart_viewport, LV_ALIGN_BOTTOM_MID, 0, -18);
    lv_obj_set_style_bg_opa(s_chart_viewport, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_chart_viewport, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_chart_viewport, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(s_chart_viewport, 0, LV_PART_MAIN);
    /*
     * Keep programmatic scrolling for the fixed snap animation, but disable
     * native pointer dragging.  Press/release swipes are handled by the chart.
     */
    lv_obj_set_scrollable(s_chart_viewport, true);
    lv_obj_set_scroll_dir(s_chart_viewport, LV_DIR_NONE);
    lv_obj_set_scrollbar_mode(s_chart_viewport, LV_SCROLLBAR_MODE_OFF);

    s_chart = lv_chart_create(s_chart_viewport);
    lv_obj_set_height(s_chart, 92);
    lv_obj_align(s_chart, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_scrollable(s_chart, false);
    lv_obj_set_clickable(s_chart, true);
    lv_obj_set_style_pad_all(s_chart, 0, LV_PART_MAIN);
    lv_obj_add_event_cb(
        s_chart, w_chart_touch_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(
        s_chart, w_chart_touch_event, LV_EVENT_RELEASED, NULL);
    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    /* Clean lines without a marker dot at each hourly sample. */
    lv_obj_set_style_width(s_chart, 0, LV_PART_INDICATOR);
    lv_obj_set_style_height(s_chart, 0, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_chart, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(s_chart, 0, LV_PART_INDICATOR);
    lv_chart_set_point_count(s_chart, W_CHART_POINTS);
    lv_chart_set_axis_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
    lv_chart_set_div_line_count(s_chart, 3, 8);
    lv_obj_set_style_bg_color(
        s_chart, ui_theme_get_color(UI_THEME_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_chart, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_chart, 0, LV_PART_MAIN);
    lv_obj_set_style_line_color(
        s_chart, ui_theme_get_color(UI_THEME_COLOR_GRID), LV_PART_MAIN);
    lv_obj_set_style_line_opa(s_chart, LV_OPA_50, LV_PART_MAIN);
    /* Series stroke thickness; LV_PART_MAIN above only styles grid lines. */
    lv_obj_set_style_line_width(s_chart, 1, LV_PART_ITEMS);

    for (size_t i = 0U; i < W_CHART_SERIES; ++i) {
        s_chart_series[i] = lv_chart_add_series(
            s_chart, lv_color_hex(s_chart_metric_colors[i]),
            LV_CHART_AXIS_PRIMARY_Y);
        for (size_t point = 0U; point < W_CHART_POINTS; ++point)
            s_chart_values[i][point] = LV_CHART_POINT_NONE;
        if (s_chart_series[i] != NULL) {
            /* The chart reads this fixed 744-point PSRAM buffer directly. */
            lv_chart_set_series_ext_y_array(
                s_chart, s_chart_series[i], s_chart_values[i]);
        }
    }

    /* A bright today boundary makes the default 7+7-day split explicit. */
    s_chart_today_marker = lv_obj_create(s_chart_viewport);
    lv_obj_set_size(s_chart_today_marker, 2, 76);
    lv_obj_set_pos(s_chart_today_marker, 0, 8);
    lv_obj_set_style_bg_color(
        s_chart_today_marker,
        ui_theme_get_color(UI_THEME_COLOR_BRIGHT_GREEN), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(
        s_chart_today_marker, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_chart_today_marker, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_chart_today_marker, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(s_chart_today_marker, false);
    lv_obj_set_clickable(s_chart_today_marker, false);
    lv_obj_set_hidden(s_chart_today_marker, true);

    lv_obj_t *date_row = lv_obj_create(card);
    lv_obj_set_size(date_row, lv_pct(100), 12);
    lv_obj_align(date_row, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_opa(date_row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(date_row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(date_row, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(date_row, false);
    /*
     * All three labels share identical full-width bounds.  Their text
     * alignment alone places the dates at the left edge, true centre,
     * and right edge without flex-width rounding between columns.
     */
    for (size_t point = 0U; point < W_CHART_RANGE_COUNT; ++point) {
        s_chart_day_label[point] = w_label(
            date_row, "--/--", UI_FONT_REGULAR(7), UI_COLOR_MUTED);
        lv_obj_set_width(s_chart_day_label[point], lv_pct(100));
        lv_obj_set_height(s_chart_day_label[point], 10);
        lv_obj_align(
            s_chart_day_label[point], LV_ALIGN_TOP_LEFT, 0, 0);
        const lv_text_align_t date_alignment =
            point == 0U ? LV_TEXT_ALIGN_LEFT :
            point == 1U ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_RIGHT;
        lv_obj_set_style_text_align(
            s_chart_day_label[point], date_alignment, LV_PART_MAIN);
        lv_label_set_long_mode(
            s_chart_day_label[point], LV_LABEL_LONG_MODE_CLIP);
    }

    s_chart_empty = w_label(
        card, "No 30-day trend data", UI_FONT_REGULAR(8), UI_COLOR_MUTED);
    lv_obj_set_style_text_align(
        s_chart_empty, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(s_chart_empty, LV_ALIGN_CENTER, 0, 15);

    /* Start at the middle range: 7 days before today through 7 days after. */
    lv_obj_update_layout(card);
    w_chart_set_window(1U, LV_ANIM_OFF);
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
    /* Keep the full Indonesian explanatory paragraph visible across lines. */
    lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(note, 42);
    s_created = true;
#if !CONFIG_OPEN_METEO_WEATHER_ENABLE
    w_text(s_status, "Weather is disabled in this build");
#endif
#if SIBOS_CFG_LVGL_UI_ICON_GLYPH_TEST_MODE
    s_glyph_test_step = 0U;
    lv_timer_t *glyph_test_timer = lv_timer_create(
        w_glyph_test_timer_cb, 1000U, NULL);
    if (glyph_test_timer != NULL) {
        w_glyph_test_timer_cb(glyph_test_timer);
    }
#endif
    return page;
}

void weather_screen_prepare_chart_view(void)
{
    if (!s_created || s_chart_viewport == NULL || s_chart == NULL) return;
    lv_obj_t *card = lv_obj_get_parent(s_chart_viewport);
    if (card != NULL) lv_obj_update_layout(card);
    w_chart_set_window(s_chart_window, LV_ANIM_OFF);
}

void weather_screen_set_status(const telemetry_weather_snapshot_t *d)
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

    char location[100];
    if (d->configured) snprintf(location,sizeof(location),"%.3f, %.3f | %s",d->latitude,d->longitude,d->timezone);
    else strlcpy(location,"Configure location in Web Dashboard",sizeof(location));
    w_text(s_location, location);
}

void weather_screen_set_data(const telemetry_weather_snapshot_t *d)
{
    if (!s_created || d == NULL) return;
    weather_screen_set_status(d);
    char value[32];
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
    const telemetry_weather_day_t *today = NULL;
    size_t today_index = d->daily_count;
    for (size_t i = 0U; i < d->daily_count; ++i) {
        if (d->current_valid &&
            strncmp(d->daily[i].date, d->current.time, 10) == 0) {
            today = &d->daily[i];
            today_index = i;
            break;
        }
    }
    w_chart_update_day_labels(d, today_index);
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
            /* Fade from the active theme text color at <=23 C to orange at >=30 C. */
            const float heat = fminf(1.0f, fmaxf(0.0f,
                (h->temperature_c - 23.0f) / 7.0f));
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
    bool chart_has_data = false;
    bool chart_has_visible_data = false;
    /*
     * The shared Y axis is a normalized trend scale, not a common physical
     * unit: GTI/GHI 0..1200 W/m2, temperature -10..50 C, wind 0..100 km/h,
     * humidity/rain chance 0..100%, and hourly precipitation 0..20 mm.
     */
    for (size_t point = 0U; point < W_CHART_POINTS; ++point) {
        const telemetry_weather_chart_hour_t *hour = &d->chart_hours[point];
        s_chart_values[0][point] =
            w_chart_normalize(hour->gti_w_m2, 0.0f, 1200.0f);
        s_chart_values[1][point] =
            w_chart_normalize(hour->ghi_w_m2, 0.0f, 1200.0f);
        s_chart_values[2][point] =
            w_chart_normalize(hour->temperature_c, -10.0f, 50.0f);
        s_chart_values[3][point] =
            w_chart_normalize(hour->wind_speed_kmh, 0.0f, 100.0f);
        s_chart_values[4][point] =
            w_chart_normalize(hour->relative_humidity_percent, 0.0f, 100.0f);
        s_chart_values[5][point] =
            w_chart_normalize(hour->precipitation_probability, 0.0f, 100.0f);
        s_chart_values[6][point] =
            w_chart_normalize(hour->precipitation_mm, 0.0f, 20.0f);
    }

    for (size_t series = 0U; series < W_CHART_SERIES; ++series) {
        bool series_has_data = false;
        for (size_t point = 0U; point < W_CHART_POINTS; ++point) {
            if (s_chart_values[series][point] != LV_CHART_POINT_NONE) {
                series_has_data = true;
                chart_has_data = true;
                break;
            }
        }
        if (s_chart_series[series] != NULL) {
            lv_chart_hide_series(
                s_chart, s_chart_series[series], !s_chart_visible[series]);
        }
        if (s_chart_visible[series] && series_has_data)
            chart_has_visible_data = true;
    }

    lv_chart_set_axis_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
    lv_chart_refresh(s_chart);
    w_text(s_chart_empty, chart_has_data
        ? "Select a metric to display" : "No 30-day trend data");
    lv_obj_set_hidden(s_chart_empty, chart_has_visible_data);
    /* Keep the existing 15-card outlook centered on today even though the
     * backing API response now contains 31 days for the wider trend chart. */
    size_t daily_card_start = 0U;
    if (today_index < d->daily_count) {
        daily_card_start = today_index >= 7U ? today_index - 7U : 0U;
    } else if (d->daily_count > W_DAY_CARDS) {
        daily_card_start = (d->daily_count - W_DAY_CARDS) / 2U;
    }
    const size_t daily_card_end =
        daily_card_start + W_DAY_CARDS < d->daily_count
            ? daily_card_start + W_DAY_CARDS : d->daily_count;

    float max_gross_energy = 0.0f;
    for (size_t index = daily_card_start; index < daily_card_end; ++index) {
        const float energy = d->daily[index].pv_estimate_kwh;
        if (isfinite(energy) && energy >= 0.0f && energy > max_gross_energy)
            max_gross_energy = energy;
    }

    for (size_t i = 0; i < W_DAY_CARDS; ++i) {
        w_day_t *c = &s_days[i];
        const size_t daily_index = daily_card_start + i;
        if (daily_index >= daily_card_end || !d->daily[daily_index].valid) {
            lv_obj_set_hidden(c->root, true);
            continue;
        }
        lv_obj_set_hidden(c->root, false);
        const telemetry_weather_day_t *day = &d->daily[daily_index];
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
