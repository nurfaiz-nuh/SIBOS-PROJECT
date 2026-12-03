#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "device_data.h"
#include "esp_err.h"

#include "project_config.h"
#if SIBOS_CFG_DEVICES_ENABLE_PZEM004T
#include "pzem004t.h"
#endif
#if SIBOS_CFG_DEVICES_ENABLE_PZEM017
#include "pzem017.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool enable_ds3231;
    bool enable_1hz_sqw;
    bool enable_ina226;
    uint8_t ina226_address;
    float ina226_shunt_resistance_ohms;
    float ina226_maximum_current_amps; /* Calibration scale, not a hardware safety limit */
    bool enable_pzem004t;
#if SIBOS_CFG_DEVICES_ENABLE_PZEM004T
    pzem004t_config_t pzem004t;
#endif
    bool enable_pzem017;
#if SIBOS_CFG_DEVICES_ENABLE_PZEM017
    pzem017_config_t pzem017;
#endif
    uint32_t poll_interval_ms;
} device_monitor_config_t;

device_monitor_config_t device_monitor_default_config(void);
esp_err_t device_monitor_init(const device_monitor_config_t *config);
esp_err_t device_monitor_poll_once(void);
void device_monitor_task(void *arg);
void device_monitor_deinit(void);

/** Queue an RTC time update for execution by the Core-0 device monitor. */
esp_err_t device_monitor_request_rtc_set_time(const struct tm *value);

const char *device_status_name(device_status_t status);

#ifdef __cplusplus
}
#endif
