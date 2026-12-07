#pragma once

#include "device_data.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the low-priority SD writer when STORAGE_TELEMETRY_ENABLE is selected. */
esp_err_t telemetry_logger_start(void);
/* Queue the latest immutable device snapshot; never performs SD I/O here. */
esp_err_t telemetry_logger_submit(const device_data_snapshot_t *snapshot);
void telemetry_logger_stop(void);

#ifdef __cplusplus
}
#endif
