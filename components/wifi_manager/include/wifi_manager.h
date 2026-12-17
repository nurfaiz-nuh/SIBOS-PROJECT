#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_MANAGER_SSID_MAX_LEN       32
#define WIFI_MANAGER_PASSWORD_MAX_LEN   64
#define WIFI_MANAGER_IP_TEXT_LEN        16
#define WIFI_MANAGER_SAVED_NETWORK_LIMIT 5
#define WIFI_MANAGER_AP_SSID_MAX_LEN    32
#define WIFI_MANAGER_AP_PASSWORD_MAX_LEN 64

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
    bool ap_active;
} wifi_manager_status_t;

typedef struct {
    char ssid[WIFI_MANAGER_SSID_MAX_LEN + 1];
} wifi_manager_saved_network_t;

typedef struct {
    char ssid[WIFI_MANAGER_AP_SSID_MAX_LEN + 1];
    char password[WIFI_MANAGER_AP_PASSWORD_MAX_LEN + 1];
    char ip_address[WIFI_MANAGER_IP_TEXT_LEN];
    bool active;
} wifi_manager_ap_info_t;

/** Initialize the selected radio mode, load saved networks and optionally auto-connect.
 * A saved STA network is retried indefinitely with a 1..30 second exponential
 * backoff after connection failures; the recovery AP remains available.
 */
esp_err_t wifi_manager_init(void);

/** Attempt a station connection; credentials are saved after DHCP succeeds.
 * QEMU's virtual Wi-Fi backend completes the simulated association after 3 seconds.
 */
esp_err_t wifi_manager_connect(const char *ssid, const char *password);

/** Connect using the saved-network entry at the supplied zero-based index. */
esp_err_t wifi_manager_connect_saved(size_t index);

/** Disconnect the active STA connection without deleting saved credentials. */
esp_err_t wifi_manager_disconnect(void);

/** Copy saved SSID names in most-recently-connected order. */
esp_err_t wifi_manager_get_saved_networks(wifi_manager_saved_network_t *networks,
                                          size_t capacity, size_t *count);

/** Forget a saved network by its current zero-based index. */
esp_err_t wifi_manager_remove_saved_network(size_t index);

/** Read recovery Soft-AP details; password is needed to join the fallback AP. */
esp_err_t wifi_manager_get_ap_info(wifi_manager_ap_info_t *info);

/** Read a thread-safe snapshot of the current STA/AP state. */
esp_err_t wifi_manager_get_status(wifi_manager_status_t *status);

/** Return a user-facing status string for a status snapshot. */
const char *wifi_manager_status_message(const wifi_manager_status_t *status);

/** Read the latest synchronized local network time and its sync generation. */
esp_err_t wifi_manager_get_network_time(struct tm *out, uint32_t *generation);

/** Read or persist the preference to keep the RTC synchronized from network time. */
esp_err_t wifi_manager_get_network_time_enabled(bool *enabled);
esp_err_t wifi_manager_set_network_time_enabled(bool enabled);

#ifdef __cplusplus
}
#endif

#endif /* WIFI_MANAGER_H */
