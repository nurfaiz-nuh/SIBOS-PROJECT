#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TELEMETRY_WEATHER_JSON_MAX       (128U * 1024U)
#define TELEMETRY_WEATHER_RESPONSE_MAX   (TELEMETRY_WEATHER_JSON_MAX + 768U)
#define TELEMETRY_WEATHER_TIMEZONE_MAX   48U

#ifndef CONFIG_OPEN_METEO_PANEL_RATED_POWER_W
#define CONFIG_OPEN_METEO_PANEL_RATED_POWER_W 580
#endif
#ifndef CONFIG_OPEN_METEO_PANEL_TILT_DEGREES
#define CONFIG_OPEN_METEO_PANEL_TILT_DEGREES 10
#endif
#ifndef CONFIG_OPEN_METEO_PANEL_AZIMUTH_DEGREES
#define CONFIG_OPEN_METEO_PANEL_AZIMUTH_DEGREES 0
#endif
#ifndef CONFIG_OPEN_METEO_PANEL_PERFORMANCE_RATIO_PERCENT
#define CONFIG_OPEN_METEO_PANEL_PERFORMANCE_RATIO_PERCENT 100
#endif

typedef struct { bool started; bool configured; bool available; bool fetching; bool refresh_queued; bool attempted; bool has_success; double latitude; double longitude; char timezone[TELEMETRY_WEATHER_TIMEZONE_MAX + 1U]; char last_error[40]; uint64_t last_attempt_age_seconds; uint64_t last_success_age_seconds; } telemetry_weather_status_t;
#define TELEMETRY_WEATHER_HOURLY_COUNT 24U
#define TELEMETRY_WEATHER_DAILY_COUNT 31U
#define TELEMETRY_WEATHER_CHART_DAYS 31U
#define TELEMETRY_WEATHER_CHART_HOURS (TELEMETRY_WEATHER_CHART_DAYS * 24U)
typedef struct {
 char time[17]; bool valid; float temperature_c; int16_t weather_code; bool is_day;
 float precipitation_probability, precipitation_mm, rain_mm;
 float relative_humidity_percent, cloud_cover_percent, wind_speed_kmh;
} telemetry_weather_hour_t;
typedef struct {
 float ghi_w_m2, gti_w_m2, temperature_c, wind_speed_kmh;
 float relative_humidity_percent, precipitation_probability, precipitation_mm;
} telemetry_weather_chart_hour_t;
typedef struct {
 char date[11], sunrise[17], sunset[17]; bool valid; int16_t weather_code;
 float temperature_max_c, temperature_min_c, precipitation_sum_mm;
 float precipitation_probability_max, wind_speed_max_kmh, relative_humidity_mean_percent;
 float gti_exposure_kwh_m2, ghi_exposure_kwh_m2, pv_estimate_kwh;
} telemetry_weather_day_t;
typedef struct {
 bool started, configured, available, fetching, cache_restored;
 double latitude, longitude; char timezone[TELEMETRY_WEATHER_TIMEZONE_MAX + 1U];
 char last_error[40]; uint64_t updated_age_seconds; uint32_t data_revision;
 bool current_valid; telemetry_weather_hour_t current;
 uint8_t hourly_count; telemetry_weather_hour_t hourly[TELEMETRY_WEATHER_HOURLY_COUNT];
 float today_ghi_w_m2[24], today_gti_w_m2[24]; bool today_solar_valid[24];
 telemetry_weather_chart_hour_t chart_hours[TELEMETRY_WEATHER_CHART_HOURS];
 uint8_t daily_count; telemetry_weather_day_t daily[TELEMETRY_WEATHER_DAILY_COUNT];
} telemetry_weather_snapshot_t;
esp_err_t telemetry_weather_start(void);
esp_err_t telemetry_weather_get_status(telemetry_weather_status_t *status);
esp_err_t telemetry_weather_copy_snapshot(telemetry_weather_snapshot_t *snapshot);
esp_err_t telemetry_weather_set_location(double latitude, double longitude,
                                         const char *timezone);
esp_err_t telemetry_weather_request_refresh(void);
esp_err_t telemetry_weather_format_json(char *buffer, size_t capacity,
                                        size_t *length);

#ifdef __cplusplus
}
#endif
