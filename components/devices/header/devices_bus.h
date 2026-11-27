#pragma once
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Create the shared I2C0 master bus using the pin map in main/include/main.h. */
esp_err_t devices_i2c_init(void);
esp_err_t devices_i2c_deinit(void);
i2c_master_bus_handle_t devices_i2c_get_handle(void);

#ifdef __cplusplus
}
#endif
