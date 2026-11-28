#pragma once

#include <time.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque handle for the project-local DS3231 driver. */
typedef struct ds3231_device_context *ds3231_handle_t;

esp_err_t ds3231_device_init(bool enable_1hz_sqw);
esp_err_t ds3231_device_deinit(void);
esp_err_t ds3231_device_get_time(struct tm *out);
esp_err_t ds3231_device_set_time(const struct tm *value);
esp_err_t ds3231_device_get_temperature(float *out_c);
ds3231_handle_t ds3231_device_get_handle(void);

#ifdef __cplusplus
}
#endif
