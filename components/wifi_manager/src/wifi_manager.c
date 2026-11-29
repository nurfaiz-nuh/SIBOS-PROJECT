#include "wifi_manager.h"

#include <stdbool.h>
#include <string.h>

#include "wifi_config.h"

#ifndef CONFIG_WIFI_MANAGER_ENABLE
#define CONFIG_WIFI_MANAGER_ENABLE 0
#endif

#include "esp_log.h"

#if CONFIG_WIFI_MANAGER_ENABLE
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#endif

static const char *TAG = "wifi_manager";

#if CONFIG_WIFI_MANAGER_ENABLE

static esp_netif_t *s_sta_netif;
static esp_event_handler_instance_t s_wifi_event_instance;
static esp_event_handler_instance_t s_ip_event_instance;
static bool s_initialized;
static bool s_ignore_disconnect_event;

static portMUX_TYPE s_status_lock = portMUX_INITIALIZER_UNLOCKED;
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

static esp_err_t init_failed(esp_err_t error)
{
    status_set_state(WIFI_MANAGER_STATE_FAILED, error, 0);
    ESP_LOGE(TAG, "Wi-Fi station initialization failed: %s",
             esp_err_to_name(error));
    return error;
}

static void wifi_event_handler(void *arg,
                              esp_event_base_t event_base,
                              int32_t event_id,
                              void *event_data)
{
    (void)arg;

    if (event_base == WIFI_EVENT) {
        switch (event_id) {
        case WIFI_EVENT_STA_CONNECTED:
            ESP_LOGI(TAG, "Associated with access point; waiting for DHCP");
            status_set_state(WIFI_MANAGER_STATE_OBTAINING_IP, ESP_OK, 0);
            break;

        case WIFI_EVENT_STA_DISCONNECTED: {
            const wifi_event_sta_disconnected_t *event =
                (const wifi_event_sta_disconnected_t *)event_data;
            const uint16_t reason = (event != NULL) ? event->reason : 0;

            bool ignore_event;
            portENTER_CRITICAL(&s_status_lock);
            ignore_event = s_ignore_disconnect_event;
            s_ignore_disconnect_event = false;
            portEXIT_CRITICAL(&s_status_lock);

            if (ignore_event) {
                ESP_LOGI(TAG, "Previous station connection closed for reconfiguration");
                break;
            }

            ESP_LOGW(TAG, "Station disconnected (reason=%u)", (unsigned)reason);
            status_set_state(WIFI_MANAGER_STATE_FAILED, ESP_OK, reason);
            break;
        }

        default:
            break;
        }
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)event_data;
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

        ESP_LOGI(TAG, "Station received IPv4 address: %s", ip_text);
    }
}

esp_err_t wifi_manager_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    portENTER_CRITICAL(&s_status_lock);
    s_status.state = WIFI_MANAGER_STATE_UNINITIALIZED;
    s_status.last_error = ESP_OK;
    s_status.disconnect_reason = 0;
    s_status.ssid[0] = '\0';
    s_status.ip_address[0] = '\0';
    portEXIT_CRITICAL(&s_status_lock);

    /*
     * The Wi-Fi driver uses NVS by default. Do not erase the partition
     * automatically: it may contain application data in future revisions.
     */
    esp_err_t error = nvs_flash_init();
    if (error != ESP_OK) {
        return init_failed(error);
    }

    error = esp_netif_init();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        return init_failed(error);
    }

    error = esp_event_loop_create_default();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        return init_failed(error);
    }

    wifi_init_config_t wifi_init_config = WIFI_INIT_CONFIG_DEFAULT();
    error = esp_wifi_init(&wifi_init_config);
    if (error != ESP_OK) {
        return init_failed(error);
    }

    /* Credentials are supplied by the UI and intentionally remain in RAM. */
    error = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (error != ESP_OK) {
        return init_failed(error);
    }

    /*
     * Create only the default station interface. No AP interface is created
     * and the operating mode is explicitly restricted to WIFI_MODE_STA.
     */
    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (s_sta_netif == NULL) {
        return init_failed(ESP_ERR_NO_MEM);
    }

    error = esp_netif_set_hostname(s_sta_netif, WIFI_CONFIG_HOSTNAME);
    if (error != ESP_OK) {
        return init_failed(error);
    }

    /* Register after the default ESP-NETIF handlers attached to the driver. */
    error = esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL,
        &s_wifi_event_instance);
    if (error != ESP_OK) {
        return init_failed(error);
    }

    error = esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL,
        &s_ip_event_instance);
    if (error != ESP_OK) {
        return init_failed(error);
    }

    error = esp_wifi_set_mode(WIFI_MODE_STA);
    if (error != ESP_OK) {
        return init_failed(error);
    }

    error = esp_wifi_start();
    if (error != ESP_OK) {
        return init_failed(error);
    }

    s_initialized = true;
    status_set_state(WIFI_MANAGER_STATE_DISCONNECTED, ESP_OK, 0);
    ESP_LOGI(TAG, "Wi-Fi station started (hostname=%s); awaiting credentials",
             WIFI_CONFIG_HOSTNAME);
    return ESP_OK;
}

esp_err_t wifi_manager_connect(const char *ssid, const char *password)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (ssid == NULL || password == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    const size_t ssid_length = strlen(ssid);
    const size_t password_length = strlen(password);
    if (ssid_length == 0 || ssid_length > WIFI_MANAGER_SSID_MAX_LEN ||
        password_length > WIFI_MANAGER_PASSWORD_MAX_LEN) {
        return ESP_ERR_INVALID_ARG;
    }

    wifi_manager_status_t current_status;
    (void)wifi_manager_get_status(&current_status);

    if (current_status.state == WIFI_MANAGER_STATE_CONNECTING ||
        current_status.state == WIFI_MANAGER_STATE_OBTAINING_IP) {
        return ESP_ERR_INVALID_STATE;
    }

    /*
     * When changing networks from an existing connection, ignore the single
     * disconnect event generated by closing the previous association.
     */
    if (current_status.state == WIFI_MANAGER_STATE_CONNECTED) {
        portENTER_CRITICAL(&s_status_lock);
        s_ignore_disconnect_event = true;
        portEXIT_CRITICAL(&s_status_lock);

        esp_err_t disconnect_error = esp_wifi_disconnect();
        if (disconnect_error != ESP_OK) {
            portENTER_CRITICAL(&s_status_lock);
            s_ignore_disconnect_event = false;
            portEXIT_CRITICAL(&s_status_lock);
            return disconnect_error;
        }
    }

    wifi_config_t wifi_config = {0};
    memcpy(wifi_config.sta.ssid, ssid, ssid_length);
    memcpy(wifi_config.sta.password, password, password_length);

    esp_err_t error = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
    if (error != ESP_OK) {
        status_set_state(WIFI_MANAGER_STATE_FAILED, error, 0);
        return error;
    }

    portENTER_CRITICAL(&s_status_lock);
    s_status.state = WIFI_MANAGER_STATE_CONNECTING;
    s_status.last_error = ESP_OK;
    s_status.disconnect_reason = 0;
    s_status.ip_address[0] = '\0';
    (void)strlcpy(s_status.ssid, ssid, sizeof(s_status.ssid));
    portEXIT_CRITICAL(&s_status_lock);

    ESP_LOGI(TAG, "Connecting to SSID \"%s\"", ssid);
    error = esp_wifi_connect();
    if (error != ESP_OK) {
        status_set_state(WIFI_MANAGER_STATE_FAILED, error, 0);
        ESP_LOGE(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(error));
        return error;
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
        return "Starting Wi-Fi station...";
    case WIFI_MANAGER_STATE_DISCONNECTED:
        return "Enter the network name and password.";
    case WIFI_MANAGER_STATE_CONNECTING:
        return "Connecting to access point...";
    case WIFI_MANAGER_STATE_OBTAINING_IP:
        return "Connected to access point; obtaining IP...";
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
            return "Network not found. Check the SSID.";
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
            return "Wrong password or authentication failed.";
        default:
            return "Could not connect. Check signal and credentials.";
        }
    default:
        return "Wi-Fi state unknown.";
    }
}

#else /* CONFIG_WIFI_MANAGER_ENABLE */

static wifi_manager_status_t s_disabled_status = {
    .state = WIFI_MANAGER_STATE_DISABLED,
};

esp_err_t wifi_manager_init(void)
{
    ESP_LOGI(TAG, "Wi-Fi station support is disabled by build configuration");
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t wifi_manager_connect(const char *ssid, const char *password)
{
    (void)ssid;
    (void)password;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t wifi_manager_get_status(wifi_manager_status_t *status)
{
    if (status == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *status = s_disabled_status;
    return ESP_OK;
}

const char *wifi_manager_status_message(const wifi_manager_status_t *status)
{
    (void)status;
    return "Wi-Fi disabled in this build.";
}

#endif /* CONFIG_WIFI_MANAGER_ENABLE */
