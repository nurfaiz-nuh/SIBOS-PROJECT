#include "wifi_manager.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "wifi_config.h"


#include "project_config.h"
#ifndef CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
#define CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS 0
#endif


#include "esp_log.h"

#if !SIBOS_CFG_WIFI_MANAGER_ENABLE && CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#endif

#if SIBOS_CFG_WIFI_MANAGER_ENABLE
#include "esp_event.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/portmacro.h"
#endif

static const char *TAG = "wifi_manager";

#if SIBOS_CFG_WIFI_MANAGER_ENABLE

#define WIFI_MANAGER_NVS_NAMESPACE       "wifi_mgr"
#define WIFI_MANAGER_NVS_NETWORKS_KEY   "networks"
#define WIFI_MANAGER_NVS_AP_PASS_KEY    "ap_pass"
#define WIFI_MANAGER_NVS_TIME_KEY       "net_time"
#define WIFI_MANAGER_RETRY_INITIAL_MS   1000U
#define WIFI_MANAGER_RETRY_MAX_MS       30000U
#define WIFI_MANAGER_RETRY_MAX_STEP     6U
#define WIFI_MANAGER_AP_IP              "192.168.4.1"


#if SIBOS_CFG_WIFI_MANAGER_MODE_AP_ONLY
#define WIFI_MANAGER_HAS_STA 0
#define WIFI_MANAGER_HAS_AP 1
#elif SIBOS_CFG_WIFI_MANAGER_MODE_STA_ONLY
#define WIFI_MANAGER_HAS_STA 1
#define WIFI_MANAGER_HAS_AP 0
#else
#define WIFI_MANAGER_HAS_STA 1
#define WIFI_MANAGER_HAS_AP 1
#endif

typedef struct {
    char ssid[WIFI_MANAGER_SSID_MAX_LEN + 1];
    char password[WIFI_MANAGER_PASSWORD_MAX_LEN + 1];
} wifi_saved_credential_t;

static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;
static esp_event_handler_instance_t s_wifi_event_instance;
static esp_event_handler_instance_t s_ip_event_instance;
static bool s_initialized;
static bool s_ignore_disconnect_event;
static bool s_manual_disconnect_requested;
static bool s_sta_auto_retry_enabled;
static bool s_sta_retry_scheduled;
static bool s_sntp_initialized;
static bool s_network_time_enabled;
static bool s_network_time_synced;
static uint32_t s_network_time_generation;
static unsigned s_sta_retry_attempts;
static esp_timer_handle_t s_sta_retry_timer;
static char s_ap_ssid[WIFI_MANAGER_AP_SSID_MAX_LEN + 1];
static char s_ap_password[WIFI_MANAGER_AP_PASSWORD_MAX_LEN + 1];

static wifi_saved_credential_t s_saved_networks[WIFI_MANAGER_SAVED_NETWORK_LIMIT];
static size_t s_saved_network_count;
static wifi_saved_credential_t s_pending_credential;
static bool s_pending_credential_valid;
static SemaphoreHandle_t s_config_mutex;
static SemaphoreHandle_t s_sta_retry_mutex;

static portMUX_TYPE s_status_lock = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE s_time_lock = portMUX_INITIALIZER_UNLOCKED;
static wifi_manager_status_t s_status = {
    .state = WIFI_MANAGER_STATE_UNINITIALIZED,
};

static void status_set_state(wifi_manager_state_t state,
                             esp_err_t error,
                             uint16_t disconnect_reason)
{
    portENTER_CRITICAL(&s_status_lock);
    s_status.state = state;
    s_status.last_error = error;
    s_status.disconnect_reason = disconnect_reason;
    if (state != WIFI_MANAGER_STATE_CONNECTED) {
        s_status.ip_address[0] = '\0';
    }
    portEXIT_CRITICAL(&s_status_lock);
}

static void status_set_ap_active(bool active)
{
    portENTER_CRITICAL(&s_status_lock);
    s_status.ap_active = active;
    portEXIT_CRITICAL(&s_status_lock);
}

/*
 * Retry STA association indefinitely while bounding the delay between
 * attempts. The recovery SoftAP remains enabled throughout this process.
 * Retry state is protected by s_status_lock because timer and event callbacks
 * execute in different tasks.
 */
static void station_retry_timer_callback(void *arg);

static esp_err_t station_retry_timer_init(void)
{
    if (s_sta_retry_timer != NULL) {
        return ESP_OK;
    }

    const esp_timer_create_args_t timer_args = {
        .callback = station_retry_timer_callback,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "wifi_sta_retry",
        .skip_unhandled_events = true,
    };
    return esp_timer_create(&timer_args, &s_sta_retry_timer);
}

static void station_retry_cancel(bool disable_auto_retry, bool reset_backoff)
{
    if (s_sta_retry_mutex != NULL &&
        xSemaphoreTake(s_sta_retry_mutex, portMAX_DELAY) != pdTRUE) {
        ESP_LOGE(TAG, "Could not lock STA retry state for cancellation");
        return;
    }

    portENTER_CRITICAL(&s_status_lock);
    if (disable_auto_retry) {
        s_sta_auto_retry_enabled = false;
    }
    s_sta_retry_scheduled = false;
    if (reset_backoff) {
        s_sta_retry_attempts = 0U;
    }
    portEXIT_CRITICAL(&s_status_lock);

    if (s_sta_retry_timer != NULL) {
        const esp_err_t error = esp_timer_stop(s_sta_retry_timer);
        if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "Could not stop STA retry timer: %s",
                     esp_err_to_name(error));
        }
    }

    if (s_sta_retry_mutex != NULL) {
        xSemaphoreGive(s_sta_retry_mutex);
    }
}

static void station_retry_schedule(esp_err_t last_error,
                                   uint16_t disconnect_reason)
{
    if (s_sta_retry_timer == NULL) {
        ESP_LOGE(TAG, "STA retry timer is unavailable; automatic retry stopped");
        status_set_state(WIFI_MANAGER_STATE_FAILED,
                         last_error != ESP_OK ? last_error : ESP_ERR_INVALID_STATE,
                         disconnect_reason);
        return;
    }

    if (s_sta_retry_mutex != NULL &&
        xSemaphoreTake(s_sta_retry_mutex, portMAX_DELAY) != pdTRUE) {
        ESP_LOGE(TAG, "Could not lock STA retry state for scheduling");
        return;
    }

    uint32_t delay_ms = WIFI_MANAGER_RETRY_INITIAL_MS;
    unsigned attempt = 0U;
    bool should_schedule = false;

    portENTER_CRITICAL(&s_status_lock);
    if (s_sta_auto_retry_enabled && !s_manual_disconnect_requested &&
        !s_sta_retry_scheduled) {
        if (s_sta_retry_attempts < WIFI_MANAGER_RETRY_MAX_STEP) {
            s_sta_retry_attempts++;
        }
        attempt = s_sta_retry_attempts;
        const unsigned shift = attempt > 0U ? attempt - 1U : 0U;
        const uint32_t exponential_delay =
            WIFI_MANAGER_RETRY_INITIAL_MS << shift;
        delay_ms = exponential_delay > WIFI_MANAGER_RETRY_MAX_MS
            ? WIFI_MANAGER_RETRY_MAX_MS : exponential_delay;
        s_sta_retry_scheduled = true;
        s_status.state = WIFI_MANAGER_STATE_CONNECTING;
        s_status.last_error = last_error;
        s_status.disconnect_reason = disconnect_reason;
        s_status.ip_address[0] = '\0';
        should_schedule = true;
    }
    portEXIT_CRITICAL(&s_status_lock);

    if (!should_schedule) {
        if (s_sta_retry_mutex != NULL) {
            xSemaphoreGive(s_sta_retry_mutex);
        }
        return;
    }

    const esp_err_t timer_error = esp_timer_start_once(
        s_sta_retry_timer, (uint64_t)delay_ms * 1000ULL);
    if (timer_error != ESP_OK) {
        portENTER_CRITICAL(&s_status_lock);
        s_sta_retry_scheduled = false;
        s_status.state = WIFI_MANAGER_STATE_FAILED;
        s_status.last_error = timer_error;
        portEXIT_CRITICAL(&s_status_lock);
        ESP_LOGE(TAG, "Could not schedule STA retry: %s",
                 esp_err_to_name(timer_error));
        if (s_sta_retry_mutex != NULL) {
            xSemaphoreGive(s_sta_retry_mutex);
        }
        return;
    }

    ESP_LOGW(TAG,
             "STA reconnect scheduled in %lu ms (retry %u, capped backoff); "
             "recovery AP remains available",
             (unsigned long)delay_ms, attempt);
    if (s_sta_retry_mutex != NULL) {
        xSemaphoreGive(s_sta_retry_mutex);
    }
}

static void station_retry_timer_callback(void *arg)
{
    (void)arg;

    if (s_sta_retry_mutex != NULL &&
        xSemaphoreTake(s_sta_retry_mutex, portMAX_DELAY) != pdTRUE) {
        return;
    }

    bool should_retry = false;
    portENTER_CRITICAL(&s_status_lock);
    s_sta_retry_scheduled = false;
    should_retry = s_sta_auto_retry_enabled &&
                   !s_manual_disconnect_requested;
    portEXIT_CRITICAL(&s_status_lock);

    esp_err_t error = ESP_ERR_INVALID_STATE;
    if (should_retry) {
        ESP_LOGI(TAG, "Retrying saved STA connection");
        error = esp_wifi_connect();
    }

    if (s_sta_retry_mutex != NULL) {
        xSemaphoreGive(s_sta_retry_mutex);
    }

    if (should_retry && error != ESP_OK) {
        ESP_LOGW(TAG, "STA retry could not start: %s", esp_err_to_name(error));
        station_retry_schedule(error, 0U);
    }
}

static esp_err_t init_failed(esp_err_t error)
{
    status_set_state(WIFI_MANAGER_STATE_FAILED, error, 0);
    ESP_LOGE(TAG, "Wi-Fi initialization failed: %s", esp_err_to_name(error));
    return error;
}

static void network_time_sync_cb(struct timeval *tv)
{
    (void)tv;
    portENTER_CRITICAL(&s_time_lock);
    s_network_time_synced = true;
    s_network_time_generation++;
    if (s_network_time_generation == 0U) {
        s_network_time_generation = 1U;
    }
    portEXIT_CRITICAL(&s_time_lock);
    ESP_LOGI(TAG, "Network time synchronized through SNTP");
}

static void start_network_time_service(void)
{
    if (s_sntp_initialized) {
        return;
    }

    esp_sntp_config_t config =
        ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    config.sync_cb = network_time_sync_cb;
    config.wait_for_sync = false;

    const esp_err_t error = esp_netif_sntp_init(&config);
    if (error == ESP_OK) {
        s_sntp_initialized = true;
        ESP_LOGI(TAG, "SNTP service started (timezone=%s)",
                 SIBOS_CFG_WIFI_MANAGER_TIMEZONE);
    } else if (error != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "Could not start SNTP service: %s",
                 esp_err_to_name(error));
    } else {
        /* The helper can already be initialized by another application part. */
        s_sntp_initialized = true;
    }
}

static esp_err_t save_networks_to_nvs_locked(
    const wifi_saved_credential_t networks[WIFI_MANAGER_SAVED_NETWORK_LIMIT])
{
    nvs_handle_t handle;
    esp_err_t error = nvs_open(WIFI_MANAGER_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (error != ESP_OK) {
        return error;
    }

    error = nvs_set_blob(handle, WIFI_MANAGER_NVS_NETWORKS_KEY,
                         networks, sizeof(s_saved_networks));
    if (error == ESP_OK) {
        error = nvs_commit(handle);
    }
    nvs_close(handle);
    return error;
}

static void remember_connected_network(const char *ssid, const char *password)
{
    if (s_config_mutex == NULL ||
        xSemaphoreTake(s_config_mutex, portMAX_DELAY) != pdTRUE) {
        return;
    }

    wifi_saved_credential_t updated[WIFI_MANAGER_SAVED_NETWORK_LIMIT] = {0};
    size_t write_index = 1U;

    (void)strlcpy(updated[0].ssid, ssid, sizeof(updated[0].ssid));
    (void)strlcpy(updated[0].password, password, sizeof(updated[0].password));

    for (size_t i = 0; i < s_saved_network_count &&
                        write_index < WIFI_MANAGER_SAVED_NETWORK_LIMIT; ++i) {
        if (strcmp(s_saved_networks[i].ssid, ssid) == 0) {
            continue;
        }
        updated[write_index++] = s_saved_networks[i];
    }

    const esp_err_t error = save_networks_to_nvs_locked(updated);
    if (error == ESP_OK) {
        memcpy(s_saved_networks, updated, sizeof(s_saved_networks));
        s_saved_network_count = write_index;
        ESP_LOGI(TAG, "Saved Wi-Fi network %s (%u stored)",
                 ssid, (unsigned)s_saved_network_count);
    } else {
        ESP_LOGW(TAG, "Could not save Wi-Fi credentials: %s",
                 esp_err_to_name(error));
    }

    memset(updated, 0, sizeof(updated));
    xSemaphoreGive(s_config_mutex);
}

static void load_saved_settings(void)
{
    nvs_handle_t handle;
    esp_err_t error = nvs_open(WIFI_MANAGER_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (error != ESP_OK) {
        ESP_LOGW(TAG, "Could not open Wi-Fi settings namespace: %s",
                 esp_err_to_name(error));
        return;
    }

    wifi_saved_credential_t stored_networks[WIFI_MANAGER_SAVED_NETWORK_LIMIT] = {0};
    size_t blob_size = sizeof(stored_networks);
    error = nvs_get_blob(handle, WIFI_MANAGER_NVS_NETWORKS_KEY,
                         stored_networks, &blob_size);
    if (error == ESP_OK && blob_size == sizeof(stored_networks)) {
        memset(s_saved_networks, 0, sizeof(s_saved_networks));
        s_saved_network_count = 0U;

        /* Validate and compact entries so boot auto-connect always uses the
         * newest valid network, even if an older blob contains gaps. */
        for (size_t i = 0; i < WIFI_MANAGER_SAVED_NETWORK_LIMIT; ++i) {
            const size_t ssid_length =
                strnlen(stored_networks[i].ssid,
                        sizeof(stored_networks[i].ssid));
            const size_t password_length =
                strnlen(stored_networks[i].password,
                        sizeof(stored_networks[i].password));
            if (ssid_length == 0U ||
                ssid_length > WIFI_MANAGER_SSID_MAX_LEN ||
                password_length > WIFI_MANAGER_PASSWORD_MAX_LEN) {
                continue;
            }

            bool duplicate = false;
            for (size_t j = 0; j < s_saved_network_count; ++j) {
                if (strcmp(s_saved_networks[j].ssid,
                           stored_networks[i].ssid) == 0) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                s_saved_networks[s_saved_network_count++] = stored_networks[i];
            }
        }
        ESP_LOGI(TAG, "Loaded %u saved Wi-Fi network(s) from NVS",
                 (unsigned)s_saved_network_count);
    } else if (error == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "No saved Wi-Fi networks found in NVS");
    } else {
        ESP_LOGW(TAG, "Saved Wi-Fi list is unavailable or has an unexpected size");
        memset(s_saved_networks, 0, sizeof(s_saved_networks));
        s_saved_network_count = 0U;
    }
    memset(stored_networks, 0, sizeof(stored_networks));

    uint8_t network_time_flag = 0U;
    if (nvs_get_u8(handle, WIFI_MANAGER_NVS_TIME_KEY,
                   &network_time_flag) == ESP_OK) {
        s_network_time_enabled = network_time_flag != 0U;
    }

    if (SIBOS_CFG_WIFI_MANAGER_AP_PASSWORD[0] != '\0') {
        (void)strlcpy(s_ap_password, SIBOS_CFG_WIFI_MANAGER_AP_PASSWORD,
                      sizeof(s_ap_password));
    } else {
        size_t password_size = sizeof(s_ap_password);
        error = nvs_get_str(handle, WIFI_MANAGER_NVS_AP_PASS_KEY,
                            s_ap_password, &password_size);
        if (error != ESP_OK || s_ap_password[0] == '\0') {
            uint8_t random_bytes[8] = {0};
            static const char hex[] = "0123456789ABCDEF";
            esp_fill_random(random_bytes, sizeof(random_bytes));
            (void)strlcpy(s_ap_password, "SIBOS-", sizeof(s_ap_password));
            size_t offset = strlen(s_ap_password);
            for (size_t i = 0; i < sizeof(random_bytes); ++i) {
                s_ap_password[offset++] = hex[random_bytes[i] >> 4];
                s_ap_password[offset++] = hex[random_bytes[i] & 0x0FU];
            }
            s_ap_password[offset] = '\0';
            memset(random_bytes, 0, sizeof(random_bytes));

            esp_err_t store_error = nvs_set_str(
                handle, WIFI_MANAGER_NVS_AP_PASS_KEY, s_ap_password);
            if (store_error == ESP_OK) {
                store_error = nvs_commit(handle);
            }
            if (store_error != ESP_OK) {
                ESP_LOGW(TAG, "Could not persist recovery AP password: %s",
                         esp_err_to_name(store_error));
            }
        }
    }

    nvs_close(handle);
}

static esp_err_t prepare_recovery_ap(void)
{
    if (s_ap_netif == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    wifi_config_t ap_config = {0};
    const size_t ssid_length = strlen(SIBOS_CFG_WIFI_MANAGER_AP_SSID);
    const size_t password_length = strlen(s_ap_password);
    if (ssid_length == 0U || ssid_length > WIFI_MANAGER_AP_SSID_MAX_LEN ||
        password_length < 8U ||
        password_length > WIFI_MANAGER_AP_PASSWORD_MAX_LEN) {
        return ESP_ERR_INVALID_ARG;
    }

    memcpy(ap_config.ap.ssid, SIBOS_CFG_WIFI_MANAGER_AP_SSID, ssid_length);
    memcpy(ap_config.ap.password, s_ap_password, password_length);
    ap_config.ap.ssid_len = (uint8_t)ssid_length;
    ap_config.ap.channel = 1;
    ap_config.ap.max_connection = 4;
    ap_config.ap.beacon_interval = 100U;
    ap_config.ap.ssid_hidden = 0U;
    ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap_config.ap.pmf_cfg.capable = true;
    ap_config.ap.pmf_cfg.required = false;

    (void)strlcpy(s_ap_ssid, SIBOS_CFG_WIFI_MANAGER_AP_SSID,
                  sizeof(s_ap_ssid));
    return esp_wifi_set_config(WIFI_IF_AP, &ap_config);
}

static esp_err_t enable_recovery_ap(void)
{
#if SIBOS_CFG_WIFI_MANAGER_MODE_APSTA
    const esp_err_t error = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (error == ESP_OK) {
        status_set_ap_active(true);
    }
    return error;
#else
    /* AP-only is already running AP; STA-only intentionally never starts one. */
    return ESP_OK;
#endif
}

#if SIBOS_CFG_WIFI_MANAGER_MODE_STA_ONLY
static const char *wifi_auth_mode_name(wifi_auth_mode_t authmode)
{
    switch (authmode) {
    case WIFI_AUTH_OPEN: return "OPEN";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2";
    case WIFI_AUTH_ENTERPRISE: return "WPA2-ENT";
    case WIFI_AUTH_WPA3_PSK: return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
    case WIFI_AUTH_WAPI_PSK: return "WAPI";
    case WIFI_AUTH_OWE: return "OWE";
    case WIFI_AUTH_WPA3_ENT_192: return "WPA3-ENT-192";
    case WIFI_AUTH_DPP: return "DPP";
    case WIFI_AUTH_WPA3_ENTERPRISE: return "WPA3-ENT";
    case WIFI_AUTH_WPA2_WPA3_ENTERPRISE: return "WPA2/WPA3-ENT";
    case WIFI_AUTH_WPA_ENTERPRISE: return "WPA-ENT";
    case WIFI_AUTH_UNKNOWN: return "UNKNOWN";
    default: return "UNRECOGNIZED";
    }
}

#endif /* SIBOS_CFG_WIFI_MANAGER_MODE_STA_ONLY */

static const char *wifi_disconnect_reason_name(uint16_t reason)
{
    switch (reason) {
    case WIFI_REASON_AUTH_EXPIRE: return "AUTH_EXPIRE";
    case WIFI_REASON_AUTH_LEAVE: return "AUTH_LEAVE";
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT: return "4WAY_HANDSHAKE_TIMEOUT";
    case WIFI_REASON_NO_AP_FOUND: return "NO_AP_FOUND";
    case WIFI_REASON_AUTH_FAIL: return "AUTH_FAIL";
    case WIFI_REASON_ASSOC_FAIL: return "ASSOC_FAIL";
    case WIFI_REASON_HANDSHAKE_TIMEOUT: return "HANDSHAKE_TIMEOUT";
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
        return "NO_AP_FOUND_COMPATIBLE_SECURITY";
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        return "NO_AP_FOUND_AUTHMODE_THRESHOLD";
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
        return "NO_AP_FOUND_RSSI_THRESHOLD";
    default: return "OTHER";
    }
}

#if WIFI_MANAGER_HAS_STA
static esp_err_t configure_station_credentials(const char *ssid,
                                               const char *password)
{
    const size_t ssid_length = strlen(ssid);
    const size_t password_length = strlen(password);
    if (ssid_length == 0U || ssid_length > WIFI_MANAGER_SSID_MAX_LEN ||
        password_length > WIFI_MANAGER_PASSWORD_MAX_LEN) {
        return ESP_ERR_INVALID_ARG;
    }

    wifi_config_t config = {0};
    memcpy(config.sta.ssid, ssid, ssid_length);
    memcpy(config.sta.password, password, password_length);
    return esp_wifi_set_config(WIFI_IF_STA, &config);
}
#endif /* WIFI_MANAGER_HAS_STA */

#if SIBOS_CFG_WIFI_MANAGER_MODE_STA_ONLY
static void station_diagnostic_scan_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "STA-only diagnostic: scanning nearby Wi-Fi networks");

    /* NULL uses ESP-IDF's default active scan settings across supported channels. */
    const esp_err_t scan_error = esp_wifi_scan_start(NULL, true);
    if (scan_error != ESP_OK) {
        ESP_LOGW(TAG, "STA diagnostic scan failed: %s",
                 esp_err_to_name(scan_error));
        vTaskDelete(NULL);
        return;
    }

    uint16_t ap_count = 0U;
    esp_err_t error = esp_wifi_scan_get_ap_num(&ap_count);
    if (error != ESP_OK) {
        ESP_LOGW(TAG, "Could not read diagnostic scan count: %s",
                 esp_err_to_name(error));
        vTaskDelete(NULL);
        return;
    }

    wifi_ap_record_t records[20] = {0};
    uint16_t record_count = (ap_count < 20U) ? ap_count : 20U;
    if (record_count > 0U) {
        error = esp_wifi_scan_get_ap_records(&record_count, records);
        if (error != ESP_OK) {
            ESP_LOGW(TAG, "Could not read diagnostic scan records: %s",
                     esp_err_to_name(error));
            vTaskDelete(NULL);
            return;
        }
    }

    ESP_LOGI(TAG, "STA diagnostic scan: %u access point(s), listing %u",
             (unsigned)ap_count, (unsigned)record_count);
    for (uint16_t i = 0U; i < record_count; ++i) {
        ESP_LOGI(TAG,
                 "SCAN[%u] SSID=%.*s channel=%u RSSI=%d authmode=%s",
                 (unsigned)i,
                 (int)sizeof(records[i].ssid),
                 (const char *)records[i].ssid,
                 (unsigned)records[i].primary,
                 (int)records[i].rssi,
                 wifi_auth_mode_name(records[i].authmode));
    }

    memset(records, 0, sizeof(records));
    ESP_LOGI(TAG,
             "STA-only diagnostic ready; enter credentials from the device UI "
             "or choose a saved network to test association");
    vTaskDelete(NULL);
}
#endif

static void wifi_event_handler(void *arg,
                               esp_event_base_t event_base,
                               int32_t event_id,
                               void *event_data)
{
    (void)arg;

    if (event_base == WIFI_EVENT) {
        switch (event_id) {
        case WIFI_EVENT_STA_CONNECTED:
            ESP_LOGI(TAG, "Associated with SSID; waiting for DHCP");
            status_set_state(WIFI_MANAGER_STATE_OBTAINING_IP, ESP_OK, 0);
            break;

        case WIFI_EVENT_AP_PROBEREQRECVED: {
            const wifi_event_ap_probe_req_rx_t *event =
                (const wifi_event_ap_probe_req_rx_t *)event_data;
            if (event != NULL) {
                ESP_LOGI(TAG, "Recovery AP received probe request from " MACSTR
                         " (RSSI=%d dBm)",
                         MAC2STR(event->mac), event->rssi);
            }
            break;
        }

        case WIFI_EVENT_AP_START:
            ESP_LOGI(TAG, "Recovery AP is broadcasting: SSID=%s IP=%s",
                     s_ap_ssid, WIFI_MANAGER_AP_IP);
            break;

        case WIFI_EVENT_AP_WRONG_PASSWORD: {
            const wifi_event_ap_wrong_password_t *event =
                (const wifi_event_ap_wrong_password_t *)event_data;
            if (event != NULL) {
                ESP_LOGW(TAG,
                         "Recovery AP rejected client " MACSTR
                         ": WPA password did not match",
                         MAC2STR(event->mac));
            } else {
                ESP_LOGW(TAG,
                         "Recovery AP rejected a client: WPA password did not match");
            }
            break;
        }

        case WIFI_EVENT_AP_STACONNECTED: {
            const wifi_event_ap_staconnected_t *event =
                (const wifi_event_ap_staconnected_t *)event_data;
            if (event != NULL) {
                ESP_LOGI(TAG, "Recovery AP client joined: " MACSTR " (AID=%u)",
                         MAC2STR(event->mac), (unsigned)event->aid);
            }
            break;
        }

        case WIFI_EVENT_AP_STADISCONNECTED: {
            const wifi_event_ap_stadisconnected_t *event =
                (const wifi_event_ap_stadisconnected_t *)event_data;
            if (event != NULL) {
                ESP_LOGI(TAG,
                         "Recovery AP client left: " MACSTR
                         " (AID=%u, reason=%u)",
                         MAC2STR(event->mac), (unsigned)event->aid,
                         (unsigned)event->reason);
            }
            break;
        }

        case WIFI_EVENT_STA_DISCONNECTED: {
            const wifi_event_sta_disconnected_t *event =
                (const wifi_event_sta_disconnected_t *)event_data;
            const uint16_t reason = event != NULL ? event->reason : 0U;
            bool ignore_event;
            bool manual_disconnect;

            portENTER_CRITICAL(&s_status_lock);
            ignore_event = s_ignore_disconnect_event;
            s_ignore_disconnect_event = false;
            manual_disconnect = s_manual_disconnect_requested;
            s_manual_disconnect_requested = false;
            portEXIT_CRITICAL(&s_status_lock);

            if (ignore_event) {
                ESP_LOGI(TAG, "Previous STA association closed for reconfiguration");
                break;
            }

            (void)enable_recovery_ap();

            if (manual_disconnect) {
                portENTER_CRITICAL(&s_status_lock);
                s_status.state = WIFI_MANAGER_STATE_DISCONNECTED;
                s_status.last_error = ESP_OK;
                s_status.disconnect_reason = 0;
                s_status.ip_address[0] = '\0';
                s_status.ssid[0] = '\0';
                portEXIT_CRITICAL(&s_status_lock);

                station_retry_cancel(true, true);
                if (s_config_mutex != NULL &&
                    xSemaphoreTake(s_config_mutex, 0) == pdTRUE) {
                    memset(&s_pending_credential, 0, sizeof(s_pending_credential));
                    s_pending_credential_valid = false;
                    xSemaphoreGive(s_config_mutex);
                }
                ESP_LOGI(TAG, "STA disconnected by user; saved credentials retained");
                break;
            }

            portENTER_CRITICAL(&s_status_lock);
            s_status.disconnect_reason = reason;
            s_status.last_error = ESP_OK;
            s_status.ip_address[0] = '\0';
            portEXIT_CRITICAL(&s_status_lock);

#if SIBOS_CFG_WIFI_MANAGER_MODE_APSTA
            ESP_LOGW(TAG, "STA disconnected (reason=%u: %s); recovery AP enabled",
                     (unsigned)reason, wifi_disconnect_reason_name(reason));
#else
            ESP_LOGW(TAG, "STA disconnected (reason=%u: %s)",
                     (unsigned)reason, wifi_disconnect_reason_name(reason));
#endif

            station_retry_schedule(ESP_OK, reason);
            break;
        }

        default:
            break;
        }
        return;
    }

    if (event_base == IP_EVENT &&
        event_id == IP_EVENT_ASSIGNED_IP_TO_CLIENT) {
        const ip_event_assigned_ip_to_client_t *event =
            (const ip_event_assigned_ip_to_client_t *)event_data;
        if (event != NULL) {
            char client_ip[WIFI_MANAGER_IP_TEXT_LEN] = {0};
            (void)esp_ip4addr_ntoa(&event->ip, client_ip, sizeof(client_ip));
            ESP_LOGI(TAG, "Recovery AP DHCP lease: %s -> " MACSTR,
                     client_ip, MAC2STR(event->mac));
        }
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event =
            (const ip_event_got_ip_t *)event_data;
        char ip_text[WIFI_MANAGER_IP_TEXT_LEN] = {0};
        if (event != NULL) {
            (void)esp_ip4addr_ntoa(&event->ip_info.ip, ip_text, sizeof(ip_text));
        }

        portENTER_CRITICAL(&s_status_lock);
        s_status.state = WIFI_MANAGER_STATE_CONNECTED;
        s_status.last_error = ESP_OK;
        s_status.disconnect_reason = 0;
        (void)strlcpy(s_status.ip_address, ip_text, sizeof(s_status.ip_address));
        portEXIT_CRITICAL(&s_status_lock);

        station_retry_cancel(false, true);
        portENTER_CRITICAL(&s_status_lock);
        s_sta_auto_retry_enabled = true;
        portEXIT_CRITICAL(&s_status_lock);

        wifi_saved_credential_t pending = {0};
        bool save_pending = false;
        if (s_config_mutex != NULL &&
            xSemaphoreTake(s_config_mutex, portMAX_DELAY) == pdTRUE) {
            save_pending = s_pending_credential_valid;
            if (save_pending) {
                pending = s_pending_credential;
                memset(&s_pending_credential, 0, sizeof(s_pending_credential));
                s_pending_credential_valid = false;
            }
            xSemaphoreGive(s_config_mutex);
        }
        if (save_pending) {
            remember_connected_network(pending.ssid, pending.password);
            memset(&pending, 0, sizeof(pending));
        }

        ESP_LOGI(TAG, "STA connected: %s (SSID=%s)",
                 ip_text, s_status.ssid);
#if SIBOS_CFG_WIFI_MANAGER_MODE_APSTA
        /* Keep both interfaces enabled; AP and STA share the radio/channel. */
        wifi_mode_t current_mode = WIFI_MODE_NULL;
        uint8_t primary_channel = 0U;
        wifi_second_chan_t secondary_channel = WIFI_SECOND_CHAN_NONE;
        const esp_err_t mode_error = esp_wifi_get_mode(&current_mode);
        const esp_err_t channel_error =
            esp_wifi_get_channel(&primary_channel, &secondary_channel);
        if (mode_error == ESP_OK && channel_error == ESP_OK) {
            ESP_LOGI(TAG,
                     "Recovery AP remains enabled (mode=%s, shared channel=%u)",
                     current_mode == WIFI_MODE_APSTA ? "AP+STA" : "mode changed",
                     (unsigned)primary_channel);
        } else {
            ESP_LOGW(TAG,
                     "STA connected; could not read AP+STA runtime state "
                     "(mode=%s, channel=%s)",
                     esp_err_to_name(mode_error), esp_err_to_name(channel_error));
        }
#endif
        start_network_time_service();
    }
}

esp_err_t wifi_manager_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    portENTER_CRITICAL(&s_status_lock);
    memset(&s_status, 0, sizeof(s_status));
    s_status.state = WIFI_MANAGER_STATE_UNINITIALIZED;
    portEXIT_CRITICAL(&s_status_lock);

    esp_err_t error = nvs_flash_init();
    if (error != ESP_OK) {
        return init_failed(error);
    }

    s_config_mutex = xSemaphoreCreateMutex();
    if (s_config_mutex == NULL) {
        return init_failed(ESP_ERR_NO_MEM);
    }
    s_sta_retry_mutex = xSemaphoreCreateMutex();
    if (s_sta_retry_mutex == NULL) {
        return init_failed(ESP_ERR_NO_MEM);
    }
    load_saved_settings();

    (void)setenv("TZ", SIBOS_CFG_WIFI_MANAGER_TIMEZONE, 1);
    tzset();

    error = esp_netif_init();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        return init_failed(error);
    }

    error = esp_event_loop_create_default();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        return init_failed(error);
    }

    /*
     * Match the ESP-IDF SoftAP startup sequence: create and attach the
     * default network interfaces before initializing the Wi-Fi driver.
     * The default AP/STA netif helpers install their own driver handlers.
     */
    if (WIFI_MANAGER_HAS_STA) {
        s_sta_netif = esp_netif_create_default_wifi_sta();
        if (s_sta_netif == NULL) {
            return init_failed(ESP_ERR_NO_MEM);
        }
        error = esp_netif_set_hostname(s_sta_netif, WIFI_CONFIG_HOSTNAME);
        if (error != ESP_OK) {
            return init_failed(error);
        }
    }

    if (WIFI_MANAGER_HAS_AP) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
        if (s_ap_netif == NULL) {
            return init_failed(ESP_ERR_NO_MEM);
        }
    }

    wifi_init_config_t wifi_init_config = WIFI_INIT_CONFIG_DEFAULT();
    error = esp_wifi_init(&wifi_init_config);
    if (error != ESP_OK) {
        return init_failed(error);
    }

    error = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (error != ESP_OK) {
        return init_failed(error);
    }

    error = station_retry_timer_init();
    if (error != ESP_OK) {
        return init_failed(error);
    }

    error = esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL,
        &s_wifi_event_instance);
    if (error != ESP_OK) {
        return init_failed(error);
    }

    error = esp_event_handler_instance_register(
        IP_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL,
        &s_ip_event_instance);
    if (error != ESP_OK) {
        return init_failed(error);
    }

    wifi_mode_t radio_mode = WIFI_MODE_APSTA;
#if SIBOS_CFG_WIFI_MANAGER_MODE_AP_ONLY
    radio_mode = WIFI_MODE_AP;
#elif SIBOS_CFG_WIFI_MANAGER_MODE_STA_ONLY
    radio_mode = WIFI_MODE_STA;
#endif
    error = esp_wifi_set_mode(radio_mode);
    if (error != ESP_OK) {
        return init_failed(error);
    }

#if WIFI_MANAGER_HAS_AP
    /*
     * Keep the recovery AP at HT20 in both AP-only and AP+STA modes.
     * The ESP32-S3 defaults to HT40; 20 MHz is the more interoperable
     * provisioning width and avoids making the AP depend on HT40 support
     * in phones/tablets. STA remains enabled in AP+STA mode.
     */
    error = esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW20);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not set recovery AP bandwidth to HT20: %s",
                 esp_err_to_name(error));
        return init_failed(error);
    }
    wifi_bandwidth_t ap_bandwidth = WIFI_BW20;
    error = esp_wifi_get_bandwidth(WIFI_IF_AP, &ap_bandwidth);
    if (error == ESP_OK) {
        ESP_LOGI(TAG, "Recovery AP bandwidth: %s",
                 ap_bandwidth == WIFI_BW20 ? "HT20" : "HT40");
    } else {
        ESP_LOGW(TAG, "Could not read recovery AP bandwidth: %s",
                 esp_err_to_name(error));
    }
#endif

    if (WIFI_MANAGER_HAS_AP) {
        error = prepare_recovery_ap();
        if (error != ESP_OK) {
            return init_failed(error);
        }
    }

    error = esp_wifi_start();
    if (error != ESP_OK) {
        return init_failed(error);
    }

    s_initialized = true;
    status_set_ap_active(WIFI_MANAGER_HAS_AP != 0);
    status_set_state(WIFI_MANAGER_STATE_DISCONNECTED, ESP_OK, 0);

#if SIBOS_CFG_WIFI_MANAGER_MODE_AP_ONLY
    ESP_LOGW(TAG, "AP-only diagnostic mode: SSID=%s IP=%s; STA is disabled",
             s_ap_ssid, WIFI_MANAGER_AP_IP);
#elif SIBOS_CFG_WIFI_MANAGER_MODE_STA_ONLY
    ESP_LOGW(TAG, "STA-only diagnostic mode: AP is disabled; starting scan");
    if (xTaskCreate(station_diagnostic_scan_task, "wifi_diag_scan",
                    4096, NULL, 4, NULL) != pdPASS) {
        ESP_LOGW(TAG, "Could not create STA diagnostic scan task");
    }
#else
    ESP_LOGW(TAG, "Recovery AP started: SSID %s IP %s",
             s_ap_ssid, WIFI_MANAGER_AP_IP);
#endif

#if SIBOS_CFG_WIFI_MANAGER_MODE_APSTA
#if defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_SKIP_BOOT_STA_CONNECT) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_SKIP_BOOT_STA_CONNECT
    ESP_LOGW(TAG,
             "Diagnostic: skipping saved-network auto-connect at boot; "
             "%u saved network(s) retained for manual connection",
             (unsigned)s_saved_network_count);
#else
    if (s_saved_network_count > 0U) {
        wifi_saved_credential_t first = {0};
        if (xSemaphoreTake(s_config_mutex, portMAX_DELAY) == pdTRUE) {
            first = s_saved_networks[0];
            xSemaphoreGive(s_config_mutex);
        }
        if (first.ssid[0] != '\0') {
            error = configure_station_credentials(first.ssid, first.password);
            if (error == ESP_OK) {
                station_retry_cancel(false, true);
                portENTER_CRITICAL(&s_status_lock);
                s_sta_auto_retry_enabled = true;
                (void)strlcpy(s_status.ssid, first.ssid, sizeof(s_status.ssid));
                s_status.state = WIFI_MANAGER_STATE_CONNECTING;
                s_status.last_error = ESP_OK;
                s_status.disconnect_reason = 0U;
                portEXIT_CRITICAL(&s_status_lock);
                error = esp_wifi_connect();
            }
            if (error != ESP_OK) {
                ESP_LOGW(TAG, "Could not start saved-network connection: %s",
                         esp_err_to_name(error));
                station_retry_schedule(error, 0U);
            } else {
                ESP_LOGI(TAG,
                         "Trying saved network %s at boot; automatic retry "
                         "uses bounded exponential backoff",
                         first.ssid);
            }
        }
        memset(&first, 0, sizeof(first));
    } else {
        ESP_LOGI(TAG, "No saved network; recovery AP is ready for first-time setup");
    }
#endif /* SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_SKIP_BOOT_STA_CONNECT */
#elif SIBOS_CFG_WIFI_MANAGER_MODE_AP_ONLY
    ESP_LOGI(TAG, "AP-only diagnostic mode does not attempt station connections");
#else
    ESP_LOGI(TAG, "STA-only diagnostic mode skips saved-network auto-connect");
#endif

    ESP_LOGI(TAG, "Wi-Fi manager started (mode=%s, hostname=%s, timezone=%s)",
#if SIBOS_CFG_WIFI_MANAGER_MODE_AP_ONLY
             "AP-only",
#elif SIBOS_CFG_WIFI_MANAGER_MODE_STA_ONLY
             "STA-only",
#else
             "AP+STA",
#endif
             WIFI_MANAGER_HAS_STA ? WIFI_CONFIG_HOSTNAME : "disabled",
             SIBOS_CFG_WIFI_MANAGER_TIMEZONE);
    return ESP_OK;
}

esp_err_t wifi_manager_connect(const char *ssid, const char *password)
{
#if !WIFI_MANAGER_HAS_STA
    (void)ssid;
    (void)password;
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (ssid == NULL || password == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    const size_t ssid_length = strlen(ssid);
    const size_t password_length = strlen(password);
    if (ssid_length == 0U || ssid_length > WIFI_MANAGER_SSID_MAX_LEN ||
        password_length > WIFI_MANAGER_PASSWORD_MAX_LEN) {
        return ESP_ERR_INVALID_ARG;
    }

    wifi_manager_status_t current_status = {0};
    (void)wifi_manager_get_status(&current_status);
    bool retry_waiting = false;
    portENTER_CRITICAL(&s_status_lock);
    retry_waiting = s_sta_retry_scheduled;
    portEXIT_CRITICAL(&s_status_lock);
    if ((current_status.state == WIFI_MANAGER_STATE_CONNECTING &&
         !retry_waiting) ||
        current_status.state == WIFI_MANAGER_STATE_OBTAINING_IP) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t error = enable_recovery_ap();
    if (error != ESP_OK) {
        return error;
    }

    station_retry_cancel(true, true);
    portENTER_CRITICAL(&s_status_lock);
    s_manual_disconnect_requested = false;
    portEXIT_CRITICAL(&s_status_lock);

    if (current_status.state == WIFI_MANAGER_STATE_CONNECTED) {
        portENTER_CRITICAL(&s_status_lock);
        s_ignore_disconnect_event = true;
        portEXIT_CRITICAL(&s_status_lock);
        error = esp_wifi_disconnect();
        if (error != ESP_OK) {
            portENTER_CRITICAL(&s_status_lock);
            s_ignore_disconnect_event = false;
            portEXIT_CRITICAL(&s_status_lock);
            if (error != ESP_ERR_WIFI_NOT_CONNECT) {
                portENTER_CRITICAL(&s_status_lock);
                s_sta_auto_retry_enabled = true;
                portEXIT_CRITICAL(&s_status_lock);
                return error;
            }
        }
    }

    error = configure_station_credentials(ssid, password);
    if (error != ESP_OK) {
        status_set_state(WIFI_MANAGER_STATE_FAILED, error, 0);
        return error;
    }

    if (s_config_mutex != NULL &&
        xSemaphoreTake(s_config_mutex, portMAX_DELAY) == pdTRUE) {
        memset(&s_pending_credential, 0, sizeof(s_pending_credential));
        (void)strlcpy(s_pending_credential.ssid, ssid,
                      sizeof(s_pending_credential.ssid));
        (void)strlcpy(s_pending_credential.password, password,
                      sizeof(s_pending_credential.password));
        s_pending_credential_valid = true;
        xSemaphoreGive(s_config_mutex);
    }

    portENTER_CRITICAL(&s_status_lock);
    s_sta_auto_retry_enabled = true;
    s_status.state = WIFI_MANAGER_STATE_CONNECTING;
    s_status.last_error = ESP_OK;
    s_status.disconnect_reason = 0;
    s_status.ip_address[0] = '\0';
    (void)strlcpy(s_status.ssid, ssid, sizeof(s_status.ssid));
    portEXIT_CRITICAL(&s_status_lock);

    ESP_LOGI(TAG, "Connecting to SSID %s", ssid);
    error = esp_wifi_connect();
    if (error != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_connect failed: %s; retry will be scheduled",
                 esp_err_to_name(error));
        station_retry_schedule(error, 0U);
        return error;
    }

    return ESP_OK;
#endif /* WIFI_MANAGER_HAS_STA */
}

esp_err_t wifi_manager_connect_saved(size_t index)
{
    if (s_config_mutex == NULL ||
        xSemaphoreTake(s_config_mutex, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_INVALID_STATE;
    }
    if (index >= s_saved_network_count ||
        index >= WIFI_MANAGER_SAVED_NETWORK_LIMIT) {
        xSemaphoreGive(s_config_mutex);
        return ESP_ERR_NOT_FOUND;
    }

    wifi_saved_credential_t selected = s_saved_networks[index];
    xSemaphoreGive(s_config_mutex);

    const esp_err_t error = wifi_manager_connect(selected.ssid,
                                                 selected.password);
    memset(&selected, 0, sizeof(selected));
    return error;
}

esp_err_t wifi_manager_disconnect(void)
{
#if !WIFI_MANAGER_HAS_STA
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    const esp_err_t ap_error = enable_recovery_ap();
    if (ap_error != ESP_OK) {
        return ap_error;
    }

    station_retry_cancel(true, true);
    portENTER_CRITICAL(&s_status_lock);
    s_manual_disconnect_requested = true;
    portEXIT_CRITICAL(&s_status_lock);

    const esp_err_t error = esp_wifi_disconnect();
    if (error == ESP_ERR_WIFI_NOT_CONNECT) {
        portENTER_CRITICAL(&s_status_lock);
        s_manual_disconnect_requested = false;
        s_status.state = WIFI_MANAGER_STATE_DISCONNECTED;
        s_status.last_error = ESP_OK;
        s_status.disconnect_reason = 0;
        s_status.ip_address[0] = '\0';
        s_status.ssid[0] = '\0';
        portEXIT_CRITICAL(&s_status_lock);

        station_retry_cancel(true, true);
        if (s_config_mutex != NULL &&
            xSemaphoreTake(s_config_mutex, portMAX_DELAY) == pdTRUE) {
            memset(&s_pending_credential, 0, sizeof(s_pending_credential));
            s_pending_credential_valid = false;
            xSemaphoreGive(s_config_mutex);
        }
        ESP_LOGI(TAG, "STA already disconnected; recovery AP enabled");
        return ESP_OK;
    }

    if (error != ESP_OK) {
        portENTER_CRITICAL(&s_status_lock);
        s_manual_disconnect_requested = false;
        portEXIT_CRITICAL(&s_status_lock);
        return error;
    }

    ESP_LOGI(TAG, "Manual STA disconnect requested; automatic retry disabled");
    return ESP_OK;
#endif /* WIFI_MANAGER_HAS_STA */
}

esp_err_t wifi_manager_get_saved_networks(wifi_manager_saved_network_t *networks,
                                          size_t capacity, size_t *count)
{
    if (count == NULL || (capacity > 0U && networks == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized || s_config_mutex == NULL) {
        *count = 0U;
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_config_mutex, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    size_t copied = s_saved_network_count < capacity
                        ? s_saved_network_count : capacity;
    for (size_t i = 0; i < copied; ++i) {
        (void)strlcpy(networks[i].ssid, s_saved_networks[i].ssid,
                      sizeof(networks[i].ssid));
    }
    *count = copied;
    xSemaphoreGive(s_config_mutex);
    return ESP_OK;
}

esp_err_t wifi_manager_remove_saved_network(size_t index)
{
    if (!s_initialized || s_config_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_config_mutex, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if (index >= s_saved_network_count) {
        xSemaphoreGive(s_config_mutex);
        return ESP_ERR_NOT_FOUND;
    }

    wifi_saved_credential_t updated[WIFI_MANAGER_SAVED_NETWORK_LIMIT] = {0};
    size_t write_index = 0U;
    for (size_t i = 0; i < s_saved_network_count; ++i) {
        if (i != index) {
            updated[write_index++] = s_saved_networks[i];
        }
    }

    const esp_err_t error = save_networks_to_nvs_locked(updated);
    if (error == ESP_OK) {
        memcpy(s_saved_networks, updated, sizeof(s_saved_networks));
        s_saved_network_count = write_index;
    }
    memset(updated, 0, sizeof(updated));
    xSemaphoreGive(s_config_mutex);
    return error;
}

esp_err_t wifi_manager_get_ap_info(wifi_manager_ap_info_t *info)
{
    if (info == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    memset(info, 0, sizeof(*info));
    (void)strlcpy(info->ssid, s_ap_ssid, sizeof(info->ssid));
    (void)strlcpy(info->password, s_ap_password, sizeof(info->password));

    wifi_manager_status_t status = {0};
    (void)wifi_manager_get_status(&status);
    info->active = status.ap_active;
    if (s_ap_netif != NULL) {
        esp_netif_ip_info_t ip_info = {0};
        if (esp_netif_get_ip_info(s_ap_netif, &ip_info) == ESP_OK) {
            (void)esp_ip4addr_ntoa(&ip_info.ip, info->ip_address,
                                   sizeof(info->ip_address));
        }
    }
    return ESP_OK;
}

esp_err_t wifi_manager_get_status(wifi_manager_status_t *status)
{
    if (status == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    portENTER_CRITICAL(&s_status_lock);
    *status = s_status;
    portEXIT_CRITICAL(&s_status_lock);
    return ESP_OK;
}

const char *wifi_manager_status_message(const wifi_manager_status_t *status)
{
    if (status == NULL) {
        return "Wi-Fi status unavailable.";
    }

    switch (status->state) {
    case WIFI_MANAGER_STATE_DISABLED:
        return "Wi-Fi disabled in this build.";
    case WIFI_MANAGER_STATE_UNINITIALIZED:
        return "Starting Wi-Fi...";
    case WIFI_MANAGER_STATE_DISCONNECTED:
        return status->ap_active
                   ? "Recovery AP ready; saved networks are still available."
                   : "Enter the network name and password.";
    case WIFI_MANAGER_STATE_CONNECTING:
        return status->ap_active
                   ? "Connecting to station; recovery AP remains available."
                   : "Connecting to access point...";
    case WIFI_MANAGER_STATE_OBTAINING_IP:
        return "Associated with Wi-Fi; obtaining IP address...";
    case WIFI_MANAGER_STATE_CONNECTED:
        return "Connected.";
    case WIFI_MANAGER_STATE_FAILED:
        if (status->last_error != ESP_OK) {
            return "Wi-Fi could not start. Check the device log.";
        }
        switch (status->disconnect_reason) {
        case WIFI_REASON_NO_AP_FOUND:
        case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
        case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
            return "No access point found for this SSID. Check that it is powered on and in range.";
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
            return "Wrong password or authentication failed.";
        default:
            return status->ap_active
                       ? "STA unavailable; recovery AP is ready."
                       : "Could not connect. Check signal and credentials.";
        }
    default:
        return "Wi-Fi state unknown.";
    }
}

esp_err_t wifi_manager_get_network_time(struct tm *out, uint32_t *generation)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    bool synchronized;
    uint32_t current_generation;
    portENTER_CRITICAL(&s_time_lock);
    synchronized = s_network_time_synced;
    current_generation = s_network_time_generation;
    portEXIT_CRITICAL(&s_time_lock);
    if (!synchronized) {
        return ESP_ERR_NOT_FINISHED;
    }

    const time_t now = time(NULL);
    if (now < (time_t)1609459200) {
        return ESP_ERR_NOT_FINISHED;
    }
    if (localtime_r(&now, out) == NULL) {
        return ESP_FAIL;
    }
    if (generation != NULL) {
        *generation = current_generation;
    }
    return ESP_OK;
}

esp_err_t wifi_manager_get_network_time_enabled(bool *enabled)
{
    if (enabled == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized || s_config_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_config_mutex, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    *enabled = s_network_time_enabled;
    xSemaphoreGive(s_config_mutex);
    return ESP_OK;
}

esp_err_t wifi_manager_set_network_time_enabled(bool enabled)
{
    if (!s_initialized || s_config_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_config_mutex, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    nvs_handle_t handle;
    esp_err_t error = nvs_open(WIFI_MANAGER_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (error == ESP_OK) {
        error = nvs_set_u8(handle, WIFI_MANAGER_NVS_TIME_KEY, enabled ? 1U : 0U);
        if (error == ESP_OK) {
            error = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    if (error == ESP_OK) {
        s_network_time_enabled = enabled;
    }
    xSemaphoreGive(s_config_mutex);
    return error;
}

#else /* SIBOS_CFG_WIFI_MANAGER_ENABLE */

#if CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
typedef struct {
    char ssid[WIFI_MANAGER_SSID_MAX_LEN + 1];
    char password[WIFI_MANAGER_PASSWORD_MAX_LEN + 1];
} wifi_manager_virtual_network_t;

/* QEMU-only APs: "Exist_" marks an available AP; the password is its suffix. */
static wifi_manager_virtual_network_t s_virtual_demo_networks[
    WIFI_MANAGER_SAVED_NETWORK_LIMIT] = {
    {.ssid = "Exist_Demo_Home_2.4G", .password = "Demo_Home_2.4G"},
    {.ssid = "Exist_Studio_Guest", .password = "Studio_Guest"},
    {.ssid = "Exist_ESP32_S3_Lab", .password = "ESP32_S3_Lab"},
    {.ssid = "Exist_Demo_Network_Long", .password = "Demo_Network_Long"},
};
#define WIFI_MANAGER_VIRTUAL_CONNECT_DELAY_MS 3000U

static size_t s_virtual_demo_network_count = 4U;
static bool s_virtual_demo_initialized;
static wifi_manager_status_t s_virtual_demo_status = {
    .state = WIFI_MANAGER_STATE_UNINITIALIZED,
};
static portMUX_TYPE s_virtual_demo_lock = portMUX_INITIALIZER_UNLOCKED;
static esp_timer_handle_t s_virtual_demo_connect_timer;
static uint32_t s_virtual_demo_generation;
static bool s_virtual_demo_connect_pending;
static char s_virtual_demo_pending_ssid[WIFI_MANAGER_SSID_MAX_LEN + 1];
static char s_virtual_demo_pending_password[WIFI_MANAGER_PASSWORD_MAX_LEN + 1];

/* Caller must hold s_virtual_demo_lock. */
static void virtual_demo_save_network_locked(const char *ssid,
                                             const char *password)
{
    wifi_manager_virtual_network_t updated[WIFI_MANAGER_SAVED_NETWORK_LIMIT] = {0};
    (void)strlcpy(updated[0].ssid, ssid, sizeof(updated[0].ssid));
    (void)strlcpy(updated[0].password, password, sizeof(updated[0].password));

    size_t write_index = 1U;
    for (size_t i = 0; i < s_virtual_demo_network_count &&
                        write_index < WIFI_MANAGER_SAVED_NETWORK_LIMIT; ++i) {
        if (strcmp(s_virtual_demo_networks[i].ssid, ssid) == 0) {
            continue;
        }
        updated[write_index++] = s_virtual_demo_networks[i];
    }

    memcpy(s_virtual_demo_networks, updated, sizeof(s_virtual_demo_networks));
    s_virtual_demo_network_count = write_index;
    memset(updated, 0, sizeof(updated));
}

/* Finish the simulated association after a visible three-second delay. */
static void virtual_demo_connect_timer_cb(void *argument)
{
    (void)argument;

    char ssid[WIFI_MANAGER_SSID_MAX_LEN + 1] = {0};
    char password[WIFI_MANAGER_PASSWORD_MAX_LEN + 1] = {0};
    uint32_t generation = 0U;

    portENTER_CRITICAL(&s_virtual_demo_lock);
    if (!s_virtual_demo_connect_pending) {
        portEXIT_CRITICAL(&s_virtual_demo_lock);
        return;
    }
    generation = s_virtual_demo_generation;
    (void)strlcpy(ssid, s_virtual_demo_pending_ssid, sizeof(ssid));
    (void)strlcpy(password, s_virtual_demo_pending_password,
                  sizeof(password));
    s_virtual_demo_connect_pending = false;
    memset(s_virtual_demo_pending_ssid, 0,
           sizeof(s_virtual_demo_pending_ssid));
    memset(s_virtual_demo_pending_password, 0,
           sizeof(s_virtual_demo_pending_password));
    portEXIT_CRITICAL(&s_virtual_demo_lock);

    wifi_manager_status_t completed_status = {0};
    (void)strlcpy(completed_status.ssid, ssid,
                  sizeof(completed_status.ssid));

    static const char prefix[] = "Exist_";
    const size_t prefix_length = sizeof(prefix) - 1U;
    const size_t ssid_length = strlen(ssid);
    const size_t password_length = strlen(password);

    if (ssid_length <= prefix_length ||
        strncmp(ssid, prefix, prefix_length) != 0) {
        completed_status.state = WIFI_MANAGER_STATE_FAILED;
        completed_status.last_error = ESP_ERR_NOT_FOUND;
    } else {
        const char *expected_password = ssid + prefix_length;
        const size_t expected_length = ssid_length - prefix_length;
        if (password_length != expected_length ||
            memcmp(password, expected_password, expected_length) != 0) {
            completed_status.state = WIFI_MANAGER_STATE_FAILED;
            completed_status.last_error = ESP_ERR_INVALID_CRC;
        } else {
            completed_status.state = WIFI_MANAGER_STATE_CONNECTED;
            completed_status.last_error = ESP_OK;
            (void)strlcpy(completed_status.ip_address, "192.0.2.10",
                          sizeof(completed_status.ip_address));
        }
    }

    bool applied = false;
    portENTER_CRITICAL(&s_virtual_demo_lock);
    if (generation == s_virtual_demo_generation) {
        if (completed_status.state == WIFI_MANAGER_STATE_CONNECTED) {
            virtual_demo_save_network_locked(ssid, password);
        }
        s_virtual_demo_status = completed_status;
        applied = true;
    }
    portEXIT_CRITICAL(&s_virtual_demo_lock);

    if (applied && completed_status.state == WIFI_MANAGER_STATE_CONNECTED) {
        ESP_LOGI(TAG, "QEMU Wi-Fi connected to %s (simulated IP %s)",
                 ssid, completed_status.ip_address);
    } else if (applied && completed_status.last_error == ESP_ERR_NOT_FOUND) {
        ESP_LOGW(TAG, "QEMU Wi-Fi: simulated AP not found for SSID %s", ssid);
    } else if (applied) {
        ESP_LOGW(TAG, "QEMU Wi-Fi: password mismatch for SSID %s", ssid);
    }

    memset(password, 0, sizeof(password));
}
#endif /* CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS */

#if !CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
static wifi_manager_status_t s_disabled_status = {
    .state = WIFI_MANAGER_STATE_DISABLED,
};
#endif

esp_err_t wifi_manager_init(void)
{
#if CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
    if (!s_virtual_demo_initialized) {
        const esp_timer_create_args_t timer_args = {
            .callback = virtual_demo_connect_timer_cb,
            .arg = NULL,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "wifi_demo_connect",
        };
        const esp_err_t timer_error = esp_timer_create(
            &timer_args, &s_virtual_demo_connect_timer);
        if (timer_error != ESP_OK) {
            ESP_LOGE(TAG, "Could not create QEMU Wi-Fi simulation timer: %s",
                     esp_err_to_name(timer_error));
            return timer_error;
        }

        portENTER_CRITICAL(&s_virtual_demo_lock);
        memset(&s_virtual_demo_status, 0, sizeof(s_virtual_demo_status));
        s_virtual_demo_status.state = WIFI_MANAGER_STATE_DISCONNECTED;
        s_virtual_demo_status.last_error = ESP_OK;
        portEXIT_CRITICAL(&s_virtual_demo_lock);

        s_virtual_demo_initialized = true;
        ESP_LOGI(TAG,
                 "QEMU Wi-Fi simulation ready (%u demo APs, %u ms connect delay)",
                 (unsigned)s_virtual_demo_network_count,
                 (unsigned)WIFI_MANAGER_VIRTUAL_CONNECT_DELAY_MS);
    }
    return ESP_OK;
#else
    ESP_LOGI(TAG, "Wi-Fi station and recovery AP are disabled by build configuration");
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t wifi_manager_connect(const char *ssid, const char *password)
{
#if CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
    if (ssid == NULL || password == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_virtual_demo_initialized ||
        s_virtual_demo_connect_timer == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    const size_t ssid_length = strlen(ssid);
    const size_t password_length = strlen(password);
    if (ssid_length == 0U || ssid_length > WIFI_MANAGER_SSID_MAX_LEN ||
        password_length > WIFI_MANAGER_PASSWORD_MAX_LEN) {
        return ESP_ERR_INVALID_ARG;
    }

    uint32_t generation;
    portENTER_CRITICAL(&s_virtual_demo_lock);
    if (s_virtual_demo_status.state == WIFI_MANAGER_STATE_CONNECTING ||
        s_virtual_demo_status.state == WIFI_MANAGER_STATE_OBTAINING_IP) {
        portEXIT_CRITICAL(&s_virtual_demo_lock);
        return ESP_ERR_INVALID_STATE;
    }

    generation = ++s_virtual_demo_generation;
    (void)strlcpy(s_virtual_demo_pending_ssid, ssid,
                  sizeof(s_virtual_demo_pending_ssid));
    (void)strlcpy(s_virtual_demo_pending_password, password,
                  sizeof(s_virtual_demo_pending_password));
    s_virtual_demo_connect_pending = true;

    memset(&s_virtual_demo_status, 0, sizeof(s_virtual_demo_status));
    s_virtual_demo_status.state = WIFI_MANAGER_STATE_CONNECTING;
    s_virtual_demo_status.last_error = ESP_OK;
    (void)strlcpy(s_virtual_demo_status.ssid, ssid,
                  sizeof(s_virtual_demo_status.ssid));
    portEXIT_CRITICAL(&s_virtual_demo_lock);

    const esp_err_t timer_error = esp_timer_start_once(
        s_virtual_demo_connect_timer,
        (uint64_t)WIFI_MANAGER_VIRTUAL_CONNECT_DELAY_MS * 1000ULL);
    if (timer_error != ESP_OK) {
        portENTER_CRITICAL(&s_virtual_demo_lock);
        if (generation == s_virtual_demo_generation) {
            s_virtual_demo_connect_pending = false;
            memset(s_virtual_demo_pending_ssid, 0,
                   sizeof(s_virtual_demo_pending_ssid));
            memset(s_virtual_demo_pending_password, 0,
                   sizeof(s_virtual_demo_pending_password));
            s_virtual_demo_status.state = WIFI_MANAGER_STATE_FAILED;
            s_virtual_demo_status.last_error = timer_error;
        }
        portEXIT_CRITICAL(&s_virtual_demo_lock);
        return timer_error;
    }

    ESP_LOGI(TAG, "QEMU Wi-Fi: simulating association with %s (%u ms)",
             ssid, (unsigned)WIFI_MANAGER_VIRTUAL_CONNECT_DELAY_MS);
    return ESP_OK;
#else
    (void)ssid;
    (void)password;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t wifi_manager_connect_saved(size_t index)
{
#if CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
    if (!s_virtual_demo_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    wifi_manager_virtual_network_t selected = {0};
    portENTER_CRITICAL(&s_virtual_demo_lock);
    if (index >= s_virtual_demo_network_count) {
        portEXIT_CRITICAL(&s_virtual_demo_lock);
        return ESP_ERR_NOT_FOUND;
    }
    selected = s_virtual_demo_networks[index];
    portEXIT_CRITICAL(&s_virtual_demo_lock);

    const esp_err_t error = wifi_manager_connect(selected.ssid, selected.password);
    memset(&selected, 0, sizeof(selected));
    return error;
#else
    (void)index;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t wifi_manager_disconnect(void)
{
#if CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
    if (!s_virtual_demo_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (s_virtual_demo_connect_timer != NULL) {
        (void)esp_timer_stop(s_virtual_demo_connect_timer);
    }

    portENTER_CRITICAL(&s_virtual_demo_lock);
    ++s_virtual_demo_generation;
    s_virtual_demo_connect_pending = false;
    memset(s_virtual_demo_pending_ssid, 0,
           sizeof(s_virtual_demo_pending_ssid));
    memset(s_virtual_demo_pending_password, 0,
           sizeof(s_virtual_demo_pending_password));
    memset(&s_virtual_demo_status, 0, sizeof(s_virtual_demo_status));
    s_virtual_demo_status.state = WIFI_MANAGER_STATE_DISCONNECTED;
    s_virtual_demo_status.last_error = ESP_OK;
    portEXIT_CRITICAL(&s_virtual_demo_lock);

    ESP_LOGI(TAG, "QEMU Wi-Fi disconnected (saved demo networks retained)");
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t wifi_manager_get_saved_networks(wifi_manager_saved_network_t *networks,
                                          size_t capacity, size_t *count)
{
    if (count == NULL || (capacity > 0U && networks == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    *count = 0U;

#if CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
    if (!s_virtual_demo_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    portENTER_CRITICAL(&s_virtual_demo_lock);
    const size_t copied = s_virtual_demo_network_count < capacity
                              ? s_virtual_demo_network_count : capacity;
    for (size_t i = 0; i < copied; ++i) {
        (void)strlcpy(networks[i].ssid, s_virtual_demo_networks[i].ssid,
                      sizeof(networks[i].ssid));
    }
    *count = copied;
    portEXIT_CRITICAL(&s_virtual_demo_lock);
    return ESP_OK;
#else
    (void)networks;
    (void)capacity;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t wifi_manager_remove_saved_network(size_t index)
{
#if CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
    if (!s_virtual_demo_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    portENTER_CRITICAL(&s_virtual_demo_lock);
    if (index >= s_virtual_demo_network_count) {
        portEXIT_CRITICAL(&s_virtual_demo_lock);
        return ESP_ERR_NOT_FOUND;
    }

    for (size_t i = index; i + 1U < s_virtual_demo_network_count; ++i) {
        s_virtual_demo_networks[i] = s_virtual_demo_networks[i + 1U];
    }
    memset(&s_virtual_demo_networks[s_virtual_demo_network_count - 1U],
           0, sizeof(s_virtual_demo_networks[0]));
    --s_virtual_demo_network_count;
    portEXIT_CRITICAL(&s_virtual_demo_lock);
    return ESP_OK;
#else
    (void)index;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t wifi_manager_get_ap_info(wifi_manager_ap_info_t *info)
{
    (void)info;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t wifi_manager_get_status(wifi_manager_status_t *status)
{
    if (status == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
#if CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
    if (!s_virtual_demo_initialized) {
        (void)wifi_manager_init();
    }
    portENTER_CRITICAL(&s_virtual_demo_lock);
    *status = s_virtual_demo_status;
    portEXIT_CRITICAL(&s_virtual_demo_lock);
#else
    *status = s_disabled_status;
#endif
    return ESP_OK;
}

const char *wifi_manager_status_message(const wifi_manager_status_t *status)
{
#if CONFIG_WIFI_MANAGER_VIRTUAL_DEMO_NETWORKS
    if (status == NULL) {
        return "Wi-Fi simulation status unavailable.";
    }
    switch (status->state) {
    case WIFI_MANAGER_STATE_CONNECTED:
        return "Connected to simulated access point.";
    case WIFI_MANAGER_STATE_CONNECTING:
    case WIFI_MANAGER_STATE_OBTAINING_IP:
        return "Connecting to simulated access point...";
    case WIFI_MANAGER_STATE_FAILED:
        if (status->last_error == ESP_ERR_NOT_FOUND) {
            return "AP not found. Demo SSIDs must start with Exist_.";
        }
        return "Password mismatch. Use the SSID suffix without Exist_.";
    case WIFI_MANAGER_STATE_DISCONNECTED:
        return "QEMU Wi-Fi simulator ready. Use an \"Exist_\" SSID.";
    default:
        return "Wi-Fi simulation is unavailable.";
    }
#else
    (void)status;
    return "Wi-Fi disabled in this build.";
#endif
}

esp_err_t wifi_manager_get_network_time(struct tm *out, uint32_t *generation)
{
    (void)out;
    (void)generation;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t wifi_manager_get_network_time_enabled(bool *enabled)
{
    if (enabled == NULL) return ESP_ERR_INVALID_ARG;
    *enabled = false;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t wifi_manager_set_network_time_enabled(bool enabled)
{
    (void)enabled;
    return ESP_ERR_NOT_SUPPORTED;
}

#endif /* SIBOS_CFG_WIFI_MANAGER_ENABLE */
