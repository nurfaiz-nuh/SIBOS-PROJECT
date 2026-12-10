#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TELEMETRY_WEATHER_JSON_MAX       (64U * 1024U)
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
esp_err_t telemetry_weather_start(void);
esp_err_t telemetry_weather_get_status(telemetry_weather_status_t *status);
esp_err_t telemetry_weather_set_location(double latitude, double longitude,
                                         const char *timezone);
esp_err_t telemetry_weather_request_refresh(void);
esp_err_t telemetry_weather_format_json(char *buffer, size_t capacity,
                                        size_t *length);

#ifdef __cplusplus
}
#endif
