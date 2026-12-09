#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TELEMETRY_HISTORY_MAX_POINTS 96U
#define TELEMETRY_HISTORY_DATE_LENGTH 11U

typedef enum {
    TELEMETRY_HISTORY_MISSING_UNAVAILABLE = 0,
    TELEMETRY_HISTORY_MISSING_ZERO,
} telemetry_history_missing_policy_t;

typedef struct {
    uint64_t epoch_ms;
    uint32_t sequence;
    float pzem017_voltage_v;
    float pzem004t_active_power_w;
    float ina226_power_w;
    bool pzem017_voltage_valid;
    bool pzem004t_power_valid;
    bool ina226_power_valid;
    bool pzem017_voltage_zero_filled;
    bool pzem004t_power_zero_filled;
    bool ina226_power_zero_filled;
} telemetry_history_point_t;

typedef struct {
    char date[TELEMETRY_HISTORY_DATE_LENGTH];
    bool file_available;
    bool truncated;
    size_t count;
    telemetry_history_point_t points[TELEMETRY_HISTORY_MAX_POINTS];
} telemetry_history_snapshot_t;

esp_err_t telemetry_history_read_day(
    const char *date,
    telemetry_history_missing_policy_t missing_policy,
    telemetry_history_snapshot_t *out);
esp_err_t telemetry_history_copy_today(telemetry_history_snapshot_t *out);
esp_err_t telemetry_history_get_today_date(char date[TELEMETRY_HISTORY_DATE_LENGTH]);
esp_err_t telemetry_history_refresh_today(void);
esp_err_t telemetry_history_start(void);
void telemetry_history_stop(void);

#ifdef __cplusplus
}
#endif
