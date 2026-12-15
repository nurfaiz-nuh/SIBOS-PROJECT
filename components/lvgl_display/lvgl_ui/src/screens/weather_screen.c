#include "screens/weather_screen.h"
#include "widgets/ui_components.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_theme.h"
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
typedef struct { lv_obj_t *root; lv_obj_t *value; } w_metric_t;
typedef struct { lv_obj_t *root, *icon, *time, *temp, *rain; } w_hour_t;
typedef struct { lv_obj_t *root, *icon, *date, *temp, *rain; } w_day_t;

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
    const char *v = text ? text : "";
    const char *old = lv_label_get_text(o);
    if (old == NULL || strcmp(old, v) != 0) lv_label_set_text(o, v);
}
static lv_obj_t *w_label(lv_obj_t *parent, const char *text,
                         const lv_font_t *font, uint32_t color)
{
    lv_obj_t *o = lv_label_create(parent);
    lv_label_set_text(o, text ? text : "");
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
    lv_obj_set_style_border_color(o, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(o, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(o, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(o, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(o, false);
    return o;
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
    c->root = w_card(parent, 72, 86);
    c->time = w_label(c->root, "--", UI_FONT_SEMIBOLD(10), UI_COLOR_TEXT);
    lv_obj_set_style_text_align(c->time, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(c->time, LV_ALIGN_TOP_MID, 0, 0);
    c->icon = lv_image_create(c->root);
    lv_image_set_src(c->icon, &weather_twemoji_cloud);
    lv_obj_align(c->icon, LV_ALIGN_CENTER, 0, -1);
    c->temp = w_label(c->root, "--", UI_FONT_SEMIBOLD(10), UI_COLOR_TEXT);
    lv_obj_set_style_text_align(c->temp, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(c->temp, LV_ALIGN_BOTTOM_MID, 0, -10);
    c->rain = w_label(c->root, "--", UI_FONT_REGULAR(8), UI_COLOR_MUTED);
    lv_obj_set_style_text_align(c->rain, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(c->rain, LV_ALIGN_BOTTOM_MID, 0, 0);
}
static void w_day_create(lv_obj_t *parent, size_t n)
{
    w_day_t *c = &s_days[n];
    c->root = w_card(parent, 76, 92);
    c->date = w_label(c->root, "--", UI_FONT_SEMIBOLD(10), UI_COLOR_TEXT);
    lv_obj_set_style_text_align(c->date, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(c->date, LV_ALIGN_TOP_MID, 0, 0);
    c->icon = lv_image_create(c->root);
    lv_image_set_src(c->icon, &weather_twemoji_cloud);
    lv_obj_align(c->icon, LV_ALIGN_CENTER, 0, -1);
    c->temp = w_label(c->root, "-- / --", UI_FONT_SEMIBOLD(10), UI_COLOR_TEXT);
    lv_obj_set_style_text_align(c->temp, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(c->temp, LV_ALIGN_BOTTOM_MID, 0, -10);
    c->rain = w_label(c->root, "--", UI_FONT_REGULAR(8), UI_COLOR_MUTED);
    lv_obj_set_style_text_align(c->rain, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(c->rain, LV_ALIGN_BOTTOM_MID, 0, 0);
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
    s_dot = ui_page_add_header(page, "Weather", "Open-Meteo | local forecast and solar outlook",
                               UI_DEVICE_SOURCE_NONE);
    lv_obj_t *header = lv_obj_get_parent(s_dot);
    lv_obj_t *refresh = ui_button_create_cancelable(header);
    lv_obj_set_size(refresh, 25, 25);
    lv_obj_set_style_bg_opa(refresh, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(refresh, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(refresh, 0, LV_PART_MAIN);
    lv_obj_align(refresh, LV_ALIGN_RIGHT_MID, -15, 0);
    lv_obj_add_event_cb(refresh, w_refresh_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *refresh_icon = lv_label_create(refresh);
    lv_label_set_text(refresh_icon, LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_font(refresh_icon, UI_FONT_REGULAR(14), LV_PART_MAIN);
    lv_obj_set_style_text_color(refresh_icon, lv_color_hex(UI_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_center(refresh_icon);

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
    lv_obj_t *hours = w_strip(page, 93);
    for (size_t i=0; i<W_HOUR_CARDS; ++i) {
        w_hour_create(hours, i);
        if ((i & 3U) == 3U) vTaskDelay(1);
    }
    w_chart_create(page);
    w_section(page, "15-DAY OUTLOOK", "7 past | today | 7 ahead");
    lv_obj_t *days = w_strip(page, 99);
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

    for(size_t i=0;i<W_HOUR_CARDS;i++) {
        w_hour_t *c=&s_hours[i]; bool show=i<d->hourly_count && d->hourly[i].valid;
        lv_obj_set_hidden(c->root,false); if(!show) { w_text(c->time,"--"); w_text(c->temp,"--°C"); w_text(c->rain,"--% rain"); lv_image_set_src(c->icon,&weather_twemoji_cloud); continue; }
        const telemetry_weather_hour_t *h=&d->hourly[i];
        snprintf(value,sizeof(value),"%.2s",h->time+11); w_text(c->time,value);
        if(isfinite(h->temperature_c)) snprintf(value,sizeof(value),"%.0f°C",h->temperature_c); else strlcpy(value,"--",sizeof(value)); w_text(c->temp,value);
        if(isfinite(h->precipitation_probability)) snprintf(value,sizeof(value),"%.0f%%",h->precipitation_probability); else { strlcpy(value,"--",sizeof(value)); }
        w_text(c->rain,value);
        lv_image_set_src(c->icon,w_icon(h->weather_code,h->is_day,h->time));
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
    for(size_t i=0;i<W_DAY_CARDS;i++) {
        w_day_t *c=&s_days[i]; bool show=i<d->daily_count && d->daily[i].valid;
        lv_obj_set_hidden(c->root,false); if(!show) { w_text(c->date,"--"); w_text(c->temp,"--° / --°"); w_text(c->rain,"--% rain"); lv_image_set_src(c->icon,&weather_twemoji_cloud); continue; }
        const telemetry_weather_day_t *day=&d->daily[i];
        w_text(c->date,(d->current_valid && strncmp(day->date,d->current.time,10)==0)?"TODAY":day->date+5);
        lv_image_set_src(c->icon,w_icon(day->weather_code,true,NULL));
        char hi[8]="--",lo[8]="--";
        if(isfinite(day->temperature_max_c))snprintf(hi,sizeof(hi),"%.0f",day->temperature_max_c);
        if(isfinite(day->temperature_min_c))snprintf(lo,sizeof(lo),"%.0f",day->temperature_min_c);
        snprintf(value,sizeof(value),"%s°/%s°",hi,lo); w_text(c->temp,value);
        if(isfinite(day->precipitation_probability_max))snprintf(value,sizeof(value),"%.0f%% rain",day->precipitation_probability_max);
        else { strlcpy(value,"--",sizeof(value)); }
        w_text(c->rain,value);
    }
}
