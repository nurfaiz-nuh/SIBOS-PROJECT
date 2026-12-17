#ifndef WEB_OTA_H
#define WEB_OTA_H

#include <stdbool.h>

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Register the authenticated firmware status and upload endpoints. */
esp_err_t web_ota_register_handlers(httpd_handle_t server);

/*
 * During an OTA first boot, confirm the new app only after internal storage,
 * the Core 0 network/HTTP services, and the Core 1 UI have all initialized.
 * These functions are no-ops unless the bootloader marked this app pending.
 */
esp_err_t web_ota_startup_monitor_start(void);
void web_ota_startup_report_storage_ready(bool ready);
void web_ota_startup_report_core0_ready(bool ready);
void web_ota_startup_report_ui_ready(bool ready);

#ifdef __cplusplus
}
#endif

#endif /* WEB_OTA_H */
