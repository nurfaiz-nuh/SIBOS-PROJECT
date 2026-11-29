#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_MANAGER_SSID_MAX_LEN     32
#define WIFI_MANAGER_PASSWORD_MAX_LEN 64
#define WIFI_MANAGER_IP_TEXT_LEN       16

typedef enum {
    WIFI_MANAGER_STATE_DISABLED = 0,
    WIFI_MANAGER_STATE_UNINITIALIZED,
    WIFI_MANAGER_STATE_DISCONNECTED,
    WIFI_MANAGER_STATE_CONNECTING,
    WIFI_MANAGER_STATE_OBTAINING_IP,
    WIFI_MANAGER_STATE_CONNECTED,
    WIFI_MANAGER_STATE_FAILED,
} wifi_manager_state_t;

typedef struct {
    wifi_manager_state_t state;
    esp_err_t last_error;
    uint16_t disconnect_reason;
    char ssid[WIFI_MANAGER_SSID_MAX_LEN + 1];
    char ip_address[WIFI_MANAGER_IP_TEXT_LEN];
} wifi_manager_status_t;

/**
 * Initialize ESP-NETIF and the Wi-Fi driver in STA-only mode.
 *
 * The station is started but remains disconnected until credentials are
 * submitted through wifi_manager_connect(). No Soft-AP is created.
 */
esp_err_t wifi_manager_init(void);

/**
 * Attempt one station connection using the supplied credentials.
 *
 * Credentials are kept in RAM by the Wi-Fi driver and are not persisted.
 * An empty password is permitted for open access points.
 */
esp_err_t wifi_manager_connect(const char *ssid, const char *password);

/** Read a thread-safe snapshot of the current station state. */
esp_err_t wifi_manager_get_status(wifi_manager_status_t *status);

/** Return a user-facing status string for a status snapshot. */
const char *wifi_manager_status_message(const wifi_manager_status_t *status);

#ifdef __cplusplus
}
#endif

#endif /* WIFI_MANAGER_H */
