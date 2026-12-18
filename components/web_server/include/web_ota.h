#ifndef WEB_OTA_H
#define WEB_OTA_H

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Register the authenticated firmware status and upload endpoints. */
esp_err_t web_ota_register_handlers(httpd_handle_t server);

/* A lock-protected snapshot of the active or most recent OTA operation. */
typedef enum {
    WEB_OTA_PROGRESS_IDLE = 0,
    WEB_OTA_PROGRESS_WRITING,
    WEB_OTA_PROGRESS_VALIDATING,
    WEB_OTA_PROGRESS_RESTARTING,
    WEB_OTA_PROGRESS_FAILED
} web_ota_progress_state_t;

typedef struct {
    web_ota_progress_state_t state;
    size_t bytes_written;
    size_t total_bytes;
    unsigned percent;
    esp_err_t last_error;
} web_ota_progress_t;

/* Safe to call from Core 1; this function never accesses LVGL. */
esp_err_t web_ota_get_progress(web_ota_progress_t *progress);

/* Local-display authorization handshake for authenticated browser OTA. */
#define WEB_OTA_HANDSHAKE_ID_LENGTH 32U

typedef enum {
    WEB_OTA_HANDSHAKE_IDLE = 0,
    WEB_OTA_HANDSHAKE_WAITING_FOR_DISPLAY,
    WEB_OTA_HANDSHAKE_DISPLAY_READY,
    WEB_OTA_HANDSHAKE_AUTHORIZED,
    WEB_OTA_HANDSHAKE_UPLOADING,
    WEB_OTA_HANDSHAKE_EXPIRED,
    WEB_OTA_HANDSHAKE_LOCKED,
    WEB_OTA_HANDSHAKE_CANCELLED,
    WEB_OTA_HANDSHAKE_FAILED
} web_ota_handshake_state_t;

typedef struct {
    web_ota_handshake_state_t state;
    unsigned failed_attempts;
    uint32_t remaining_ms;
    esp_err_t last_error;
} web_ota_handshake_status_t;

/* Create a 128-bit random handshake ID and start the 15-second display window. */
esp_err_t web_ota_handshake_request(char *id, size_t id_capacity);
/* Core-1 snapshot used by the Firmware screen while scanning for a request. */
esp_err_t web_ota_handshake_get_status(web_ota_handshake_status_t *status);
/* Authenticated browser status lookup; only the matching request ID is accepted. */
esp_err_t web_ota_handshake_get_status_for_id(
    const char *id, web_ota_handshake_status_t *status);
/* Claim a pending browser request for the physical display PIN dialog. */
esp_err_t web_ota_handshake_claim_display(void);
/* Commit the locally verified Owner PIN result to the active handshake. */
esp_err_t web_ota_handshake_submit_pin(
    bool pin_valid, web_ota_handshake_status_t *status);
/* Atomically consume the approved request before the OTA upload can begin. */
esp_err_t web_ota_handshake_begin_upload(const char *id);
/* Mark an interrupted upload as failed; success remains UPLOADING until reboot. */
void web_ota_handshake_finish_upload(bool success);
/* Cancel a request when the user closes the local PIN dialog. */
void web_ota_handshake_cancel(void);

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
