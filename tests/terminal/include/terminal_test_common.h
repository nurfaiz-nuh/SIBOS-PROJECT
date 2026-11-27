#pragma once

#include "esp_err.h"
#include "device_data.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Serializes terminal-test driver calls across both CPU cores. These APIs
 * must be called from FreeRTOS task context, never from an ISR.
 */
esp_err_t terminal_test_lock_take(void);
void terminal_test_lock_give(void);

/* Optional bridge into the application's cross-core latest-value snapshot. */
esp_err_t terminal_test_snapshot_load(device_data_snapshot_t *snapshot);
esp_err_t terminal_test_snapshot_publish(device_data_snapshot_t *snapshot);

#ifdef __cplusplus
}
#endif
