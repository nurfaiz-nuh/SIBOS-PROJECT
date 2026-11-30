/*
 * Minimal ESP-IDF SoftAP reference for ESP32-S3.
 *
 * This is a separate diagnostic application, not part of the main
 * lvgl_wifi firmware. It intentionally does not initialize the project's
 * Wi-Fi manager, saved-network logic, web server, captive portal, or UI.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

static const char *TAG = "simple_wifi_ap";

static void simple_wifi_ap_event_handler(void *arg,
                                         esp_event_base_t event_base,
                                         int32_t event_id,
                                         void *event_data)
{
    (void)arg;

    if (event_base != WIFI_EVENT || event_data == NULL) {
        return;
    }

    switch (event_id) {
    case WIFI_EVENT_AP_START: {
        uint8_t mac[6] = {0};
        const esp_err_t error = esp_wifi_get_mac(WIFI_IF_AP, mac);
        if (error == ESP_OK) {
            ESP_LOGI(TAG,
                     "SoftAP started: SSID=%s BSSID=%02X:%02X:%02X:%02X:%02X:%02X",
                     CONFIG_SIMPLE_WIFI_AP_SSID,
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        } else {
            ESP_LOGI(TAG, "SoftAP started: SSID=%s",
                     CONFIG_SIMPLE_WIFI_AP_SSID);
        }
        ESP_LOGI(TAG, "Default SoftAP gateway: 192.168.4.1");
        break;
    }

    case WIFI_EVENT_AP_STACONNECTED: {
        const wifi_event_ap_staconnected_t *event =
            (const wifi_event_ap_staconnected_t *)event_data;
        ESP_LOGI(TAG, "Client joined: " MACSTR " (AID=%u)",
                 MAC2STR(event->mac), (unsigned)event->aid);
        break;
    }

    case WIFI_EVENT_AP_STADISCONNECTED: {
        const wifi_event_ap_stadisconnected_t *event =
            (const wifi_event_ap_stadisconnected_t *)event_data;
        ESP_LOGW(TAG, "Client left: " MACSTR " (AID=%u, reason=%u)",
                 MAC2STR(event->mac), (unsigned)event->aid,
                 (unsigned)event->reason);
        break;
    }

    case WIFI_EVENT_AP_WRONG_PASSWORD: {
        const wifi_event_ap_wrong_password_t *event =
            (const wifi_event_ap_wrong_password_t *)event_data;
        ESP_LOGW(TAG, "Wrong WPA password from client " MACSTR,
                 MAC2STR(event->mac));
        break;
    }

    default:
        break;
    }
}

static void start_simple_wifi_ap(void)
{
    const size_t ssid_length = strlen(CONFIG_SIMPLE_WIFI_AP_SSID);
    const size_t password_length = strlen(CONFIG_SIMPLE_WIFI_AP_PASSWORD);

    if (ssid_length == 0U || ssid_length > 32U) {
        ESP_LOGE(TAG, "SSID must contain between 1 and 32 bytes");
        return;
    }

    if (password_length != 0U &&
        (password_length < 8U || password_length > 63U)) {
        ESP_LOGE(TAG, "WPA2 password must contain 8 to 63 characters");
        return;
    }

    /*
     * Do not erase NVS automatically. This diagnostic should never destroy
     * settings that may belong to another firmware installed on the board.
     */
    esp_err_t error = nvs_flash_init();
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "NVS initialization failed: %s",
                 esp_err_to_name(error));
        return;
    }

    error = esp_netif_init();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "Network interface initialization failed: %s",
                 esp_err_to_name(error));
        return;
    }

    error = esp_event_loop_create_default();
    if (error != ESP_OK && error != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "Default event loop creation failed: %s",
                 esp_err_to_name(error));
        return;
    }

    esp_netif_t *ap_netif = esp_netif_create_default_wifi_ap();
    if (ap_netif == NULL) {
        ESP_LOGE(TAG, "Could not create the default SoftAP interface");
        return;
    }

    wifi_init_config_t wifi_init_config = WIFI_INIT_CONFIG_DEFAULT();
    error = esp_wifi_init(&wifi_init_config);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi initialization failed: %s",
                 esp_err_to_name(error));
        return;
    }

    error = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not select RAM Wi-Fi storage: %s",
                 esp_err_to_name(error));
        return;
    }

    error = esp_event_handler_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID,
        simple_wifi_ap_event_handler, NULL);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not register Wi-Fi event handler: %s",
                 esp_err_to_name(error));
        return;
    }

    wifi_config_t ap_config = {0};
    memcpy(ap_config.ap.ssid, CONFIG_SIMPLE_WIFI_AP_SSID, ssid_length);
    ap_config.ap.ssid_len = (uint8_t)ssid_length;
    ap_config.ap.channel = 1U;
    ap_config.ap.max_connection = 4U;
    ap_config.ap.beacon_interval = 100U;
    ap_config.ap.ssid_hidden = 0U;

    if (password_length == 0U) {
        ap_config.ap.authmode = WIFI_AUTH_OPEN;
        ap_config.ap.pmf_cfg.capable = false;
        ap_config.ap.pmf_cfg.required = false;
        ESP_LOGW(TAG, "Starting an OPEN diagnostic AP; do not use for normal operation");
    } else {
        memcpy(ap_config.ap.password,
               CONFIG_SIMPLE_WIFI_AP_PASSWORD, password_length);
        ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;
        ap_config.ap.pmf_cfg.capable = true;
        ap_config.ap.pmf_cfg.required = false;
    }

    error = esp_wifi_set_mode(WIFI_MODE_AP);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not select AP mode: %s",
                 esp_err_to_name(error));
        return;
    }

    /*
     * Match the current project diagnostic's HT20 setting so the comparison
     * focuses on the AP initialization/configuration path, not channel width.
     */
    error = esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW20);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not set HT20 bandwidth: %s",
                 esp_err_to_name(error));
        return;
    }

    error = esp_wifi_set_config(WIFI_IF_AP, &ap_config);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not apply SoftAP configuration: %s",
                 esp_err_to_name(error));
        return;
    }

    error = esp_wifi_start();
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not start SoftAP: %s",
                 esp_err_to_name(error));
        return;
    }

    ESP_LOGI(TAG,
             "Simple SoftAP is running: channel=1, bandwidth=HT20, max_clients=4");
    ESP_LOGI(TAG, "DHCP is provided by the default SoftAP network interface");
}

void app_main(void)
{
    ESP_LOGI(TAG, "Starting standalone ESP32-S3 SoftAP diagnostic");
    start_simple_wifi_ap();
}
