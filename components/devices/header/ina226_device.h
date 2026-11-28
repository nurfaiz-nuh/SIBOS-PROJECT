#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define INA226_I2C_ADDRESS_DEFAULT 0x40U

/**
 * INA226 comparator function. The chip has one Alert Limit Register, so only
 * one comparator function can be active at a time.
 */
typedef enum {
    INA226_ALERT_SHUNT_OVER_VOLTAGE = 0,
    INA226_ALERT_SHUNT_UNDER_VOLTAGE,
    INA226_ALERT_BUS_OVER_VOLTAGE,
    INA226_ALERT_BUS_UNDER_VOLTAGE,
    INA226_ALERT_POWER_OVER_LIMIT,
    INA226_ALERT_CONVERSION_READY,
} ina226_alert_t;

typedef struct {
    float bus_voltage_v;
    float shunt_voltage_v;
    float current_a;
    float power_w;
} ina226_measurements_t;

/** Opaque handle for the project-local INA226 driver. */
typedef struct ina226_device_context *ina226_handle_t;

typedef void (*ina226_alert_callback_t)(void *user_ctx);

typedef struct {
    uint8_t address; /* 0 selects INA226_I2C_ADDRESS_DEFAULT (0x40). */
    float shunt_resistance_ohms;
    float maximum_current_amps;
    ina226_alert_t alert;
    float alert_limit;
    bool configure_alert;
    ina226_alert_callback_t alert_callback;
    void *alert_user_ctx;
} ina226_device_config_t;

esp_err_t ina226_device_init(const ina226_device_config_t *config);
esp_err_t ina226_device_deinit(void);
esp_err_t ina226_device_read(ina226_measurements_t *out);
esp_err_t ina226_device_set_alert(ina226_alert_t alert, float limit,
                                  bool active_high, bool latched);
ina226_handle_t ina226_device_get_handle(void);

#ifdef __cplusplus
}
#endif
