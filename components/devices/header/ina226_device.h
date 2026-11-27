#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "ina226.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*ina226_alert_callback_t)(void *user_ctx);

typedef struct {
    uint8_t address;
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
esp_err_t ina226_device_set_alert(ina226_alert_t alert, float limit, bool active_high, bool latched);
ina226_handle_t ina226_device_get_handle(void);

#ifdef __cplusplus
}
#endif
