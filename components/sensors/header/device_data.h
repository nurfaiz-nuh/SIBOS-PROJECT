#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"
#include "sys_mon.h"
#include "freertos/FreeRTOS.h"

/* Keep the published snapshot independent of optional vendor driver headers. */
typedef struct {
    float bus_voltage_v;
    float shunt_voltage_v;
    float current_a;
    float power_w;
} device_ina226_measurements_t;

typedef struct {
    float voltage_v;
    float current_a;
    float active_power_w;
    uint32_t energy_wh;
    float frequency_hz;
    float power_factor;
    bool alarm;
} device_pzem004t_measurements_t;

typedef struct {
    float voltage_v;
    float current_a;
    float power_w;
    uint32_t energy_wh;
    bool high_voltage_alarm;
    bool low_voltage_alarm;
} device_pzem017_measurements_t;

#ifdef __cplusplus
extern "C" {
#endif

/** Per-device connectivity/lifecycle state published to both CPU cores. */
typedef enum {
    DEVICE_STATUS_DISABLED = 0,
    DEVICE_STATUS_UNINITIALIZED,
    DEVICE_STATUS_READY,
    DEVICE_STATUS_UNAVAILABLE,
    DEVICE_STATUS_RECOVERING,
} device_status_t;

/** Immutable-by-convention measurement and connectivity snapshot. */
typedef struct {
    uint32_t sequence;
    int64_t sampled_at_us; /* esp_timer_get_time() timebase; monotonic */

    /* Shared system resources, sampled by the Core-0 device monitor. */
    sys_mon_snapshot_t system;

    struct tm date_time;
    bool rtc_time_valid;
    float rtc_temperature_c;
    bool rtc_temperature_valid;
    esp_err_t rtc_last_error;

    /* ESP32-S3 internal die temperature (not ambient temperature). */
    float mcu_temperature_c;
    bool mcu_temperature_valid;
    esp_err_t mcu_temperature_last_error;

    /* External DS18B20 temperature probe on the board's 1-Wire GPIO. */
    float ds18b20_temperature_c;
    bool ds18b20_temperature_valid;
    esp_err_t ds18b20_temperature_last_error;

    device_status_t rtc_status;
    uint32_t rtc_init_attempts;
    uint32_t rtc_consecutive_failures;
    int64_t rtc_last_success_us;
    int64_t rtc_next_retry_us;

    device_ina226_measurements_t ina226;
    bool ina226_valid;
    esp_err_t ina226_last_error;
    device_status_t ina226_status;
    uint32_t ina226_init_attempts;
    uint32_t ina226_consecutive_failures;
    int64_t ina226_last_success_us;
    int64_t ina226_next_retry_us;

    device_pzem004t_measurements_t pzem004t;
    bool pzem004t_responding; /* Last poll received a matching address + valid Modbus CRC. */
    bool pzem004t_valid;      /* Last poll returned a valid measurement register block. */
    esp_err_t pzem004t_last_error;
    device_status_t pzem004t_status;
    uint32_t pzem004t_init_attempts;
    uint32_t pzem004t_consecutive_failures;
    int64_t pzem004t_last_success_us;
    int64_t pzem004t_next_retry_us;

    device_pzem017_measurements_t pzem017;
    bool pzem017_responding; /* Last poll received a matching address + valid Modbus CRC. */
    bool pzem017_valid;      /* Last poll returned a valid measurement register block. */
    esp_err_t pzem017_last_error;
    device_status_t pzem017_status;
    uint32_t pzem017_init_attempts;
    uint32_t pzem017_consecutive_failures;
    int64_t pzem017_last_success_us;
    int64_t pzem017_next_retry_us;
} device_data_snapshot_t;

esp_err_t device_data_init(UBaseType_t queue_depth);
esp_err_t device_data_publish(const device_data_snapshot_t *snapshot);
esp_err_t device_data_get_snapshot(device_data_snapshot_t *out,
                                   TickType_t wait_ticks);
esp_err_t device_data_receive(device_data_snapshot_t *out,
                              TickType_t wait_ticks);
esp_err_t device_data_clear_queue(void);

#ifdef __cplusplus
}
#endif
