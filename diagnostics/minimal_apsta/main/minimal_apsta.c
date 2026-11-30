/* Minimal ESP32-S3 AP+STA diagnostic; STA is deliberately never connected. */
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "nvs_flash.h"

static const char *TAG = "minimal_apsta";

static void log_heap(const char *stage)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG, "HEAP %s: internal_free=%u largest_internal=%u min_internal=%u",
             stage, (unsigned)heap_caps_get_free_size(caps),
             (unsigned)heap_caps_get_largest_free_block(caps),
             (unsigned)heap_caps_get_minimum_free_size(caps));
}

static void wifi_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *data)
{
    (void)arg;
    if (base != WIFI_EVENT) return;
    switch (id) {
    case WIFI_EVENT_AP_START: {
        uint8_t mac[6] = {0};
        if (esp_wifi_get_mac(WIFI_IF_AP, mac) == ESP_OK)
            ESP_LOGI(TAG, "AP_START: SSID=%s BSSID=" MACSTR,
                     CONFIG_SIMPLE_WIFI_AP_SSID, MAC2STR(mac));
        else
            ESP_LOGI(TAG, "AP_START: SSID=%s", CONFIG_SIMPLE_WIFI_AP_SSID);
        break;
    }
    case WIFI_EVENT_AP_STACONNECTED: {
        const wifi_event_ap_staconnected_t *e = data;
        ESP_LOGI(TAG, "AP_STACONNECTED: " MACSTR " AID=%u",
                 MAC2STR(e->mac), (unsigned)e->aid);
        break;
    }
    case WIFI_EVENT_AP_STADISCONNECTED: {
        const wifi_event_ap_stadisconnected_t *e = data;
        ESP_LOGW(TAG, "AP_STADISCONNECTED: " MACSTR " AID=%u reason=%u",
                 MAC2STR(e->mac), (unsigned)e->aid, (unsigned)e->reason);
        break;
    }
    case WIFI_EVENT_AP_WRONG_PASSWORD: {
        const wifi_event_ap_wrong_password_t *e = data;
        ESP_LOGW(TAG, "AP_WRONG_PASSWORD: " MACSTR, MAC2STR(e->mac));
        break;
    }
    case WIFI_EVENT_STA_START:
        ESP_LOGI(TAG, "STA_START: intentionally idle; no esp_wifi_connect()");
        break;
    default:
        break;
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Starting minimal APSTA diagnostic (STA deliberately idle)");
    log_heap("before_init");
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) { ESP_LOGE(TAG, "nvs_flash_init: %s", esp_err_to_name(err)); return; }
    err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) { ESP_LOGE(TAG, "esp_netif_init: %s", esp_err_to_name(err)); return; }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) { ESP_LOGE(TAG, "event loop: %s", esp_err_to_name(err)); return; }

    esp_netif_t *sta = esp_netif_create_default_wifi_sta();
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    if (sta == NULL || ap == NULL) { ESP_LOGE(TAG, "Could not create both default Wi-Fi netifs"); return; }

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&init);
    if (err != ESP_OK) { ESP_LOGE(TAG, "esp_wifi_init: %s", esp_err_to_name(err)); return; }
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) { ESP_LOGE(TAG, "esp_wifi_set_storage: %s", esp_err_to_name(err)); return; }
    err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL);
    if (err != ESP_OK) { ESP_LOGE(TAG, "event handler: %s", esp_err_to_name(err)); return; }

    wifi_config_t ap_cfg = {0};
    const size_t ssid_len = strlen(CONFIG_SIMPLE_WIFI_AP_SSID);
    const size_t pass_len = strlen(CONFIG_SIMPLE_WIFI_AP_PASSWORD);
    memcpy(ap_cfg.ap.ssid, CONFIG_SIMPLE_WIFI_AP_SSID, ssid_len);
    ap_cfg.ap.ssid_len = (uint8_t)ssid_len;
    ap_cfg.ap.channel = 1;
    ap_cfg.ap.max_connection = 4;
    ap_cfg.ap.beacon_interval = 100;
    ap_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    memcpy(ap_cfg.ap.password, CONFIG_SIMPLE_WIFI_AP_PASSWORD, pass_len);
    ap_cfg.ap.pmf_cfg.capable = true;
    ap_cfg.ap.pmf_cfg.required = false;

    err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) { ESP_LOGE(TAG, "set APSTA mode: %s", esp_err_to_name(err)); return; }
    err = esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW20);
    if (err != ESP_OK) { ESP_LOGE(TAG, "set AP HT20: %s", esp_err_to_name(err)); return; }
    err = esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    if (err != ESP_OK) { ESP_LOGE(TAG, "set AP config: %s", esp_err_to_name(err)); return; }

    log_heap("before_start");
    err = esp_wifi_start();
    if (err != ESP_OK) { ESP_LOGE(TAG, "esp_wifi_start: %s", esp_err_to_name(err)); return; }
    log_heap("after_start");
    ESP_LOGI(TAG, "APSTA diagnostic running: channel=1 HT20; STA exists but is idle");
    ESP_LOGI(TAG, "Test AP at 192.168.4.1; DHCP supplied by WIFI_AP_DEF");
}
