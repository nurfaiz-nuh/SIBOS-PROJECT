#include "core0_task.h"

#include "device_data.h"
#include "device_monitor.h"
#include "terminal_command.h"
#include "terminal_tests.h"
#include "wifi_manager.h"
#include "web_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "core0_task";

void core0_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Core 0 task started");

    esp_err_t err = device_data_init(8);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "Device data initialization failed: %s", esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }

    /* Wi-Fi owns its own event task; initialize it on Core 0, not LVGL Core 1. */
    err = wifi_manager_init();
    if (err != ESP_OK && err != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "Wi-Fi station is unavailable: %s", esp_err_to_name(err));
    }

    /* The HTTP service follows the STA address and starts after DHCP succeeds. */
    err = web_server_init();
    if (err != ESP_OK && err != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "Web server did not initialize: %s", esp_err_to_name(err));
    }

#if defined(CONFIG_TERMINAL_COMMAND_ENABLE) && CONFIG_TERMINAL_COMMAND_ENABLE
    err = terminal_command_start();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB Serial/JTAG command console did not start: %s",
                 esp_err_to_name(err));
    }
#endif

#if defined(CONFIG_TERMINAL_TESTS_AUTO_START) && CONFIG_TERMINAL_TESTS_AUTO_START
    /*
     * Standalone terminal tests own their device drivers in this mode.
     * They do not run beside device_monitor, preventing duplicate driver
     * initialization. The selected devices are attempted independently.
     */
    err = terminal_tests_start_enabled();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "One or more terminal tests did not initialize: %s",
                 esp_err_to_name(err));
    }

    ESP_LOGI(TAG, "Terminal device tests running (poll=%lu ms)",
             (unsigned long)terminal_tests_poll_interval_ms());

    while (true) {
        err = terminal_tests_poll_enabled();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "One or more terminal test reads failed: %s",
                     esp_err_to_name(err));
        }
        vTaskDelay(pdMS_TO_TICKS(terminal_tests_poll_interval_ms()));
    }

#elif defined(CONFIG_DEVICES_MONITOR_ENABLE) && CONFIG_DEVICES_MONITOR_ENABLE
    device_monitor_config_t config = device_monitor_default_config();
    err = device_monitor_init(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Device monitor configuration failed: %s", esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Independent device monitoring started (poll=%lu ms)",
             (unsigned long)config.poll_interval_ms);

    /* Each enabled device retries independently; no sensor gates the others. */
    while (true) {
        err = device_monitor_poll_once();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Device snapshot publish failed: %s", esp_err_to_name(err));
        }
        vTaskDelay(pdMS_TO_TICKS(config.poll_interval_ms));
    }

#else
    ESP_LOGI(TAG, "Device monitor and automatic terminal tests are disabled");
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
#endif
}
