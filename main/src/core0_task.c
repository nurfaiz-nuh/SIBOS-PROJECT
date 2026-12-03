#include "core0_task.h"
#include "core1_task.h"

#include "device_data.h"
#include "device_monitor.h"
#include "control_manager.h"
#include "terminal_command.h"
#include "terminal_tests.h"
#include "wifi_manager.h"
#include "web_server.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "project_config.h"

static const char *TAG = "core0_task";
#define CORE1_STARTUP_DELAY_MS 2000U

#if (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED)
static void log_diagnostic_internal_heap(const char *stage)
{
    const uint32_t internal_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    const uint32_t psram_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG,
             "DIAG HEAP %s: internal_free=%u internal_largest=%u internal_min=%u "
             "psram_free=%u psram_largest=%u psram_min=%u",
             stage,
             (unsigned)heap_caps_get_free_size(internal_caps),
             (unsigned)heap_caps_get_largest_free_block(internal_caps),
             (unsigned)heap_caps_get_minimum_free_size(internal_caps),
             (unsigned)heap_caps_get_free_size(psram_caps),
             (unsigned)heap_caps_get_largest_free_block(psram_caps),
             (unsigned)heap_caps_get_minimum_free_size(psram_caps));
}
#endif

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

    /*
     * The board-control manager owns BOARD_OPTO_AND_LED, the hardware switch,
     * and the active buzzer. Install its IRAM GPIO ISR service before the
     * INA226 driver registers any other per-pin GPIO interrupt handler.
     */
    err = control_manager_init();
    if (err != ESP_OK && err != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGE(TAG, "Board control initialization failed: %s",
                 esp_err_to_name(err));
    }

    /* Wi-Fi owns its own event task; initialize it on Core 0, not LVGL Core 1. */
#if (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED)
    log_diagnostic_internal_heap("before_wifi_manager");
#endif
    err = wifi_manager_init();
#if (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED)
    log_diagnostic_internal_heap("after_wifi_manager");
#endif
    if (err != ESP_OK && err != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "Wi-Fi station is unavailable: %s", esp_err_to_name(err));
    }

    /* The HTTP service follows the STA address and starts after DHCP succeeds. */
    err = web_server_init();
    if (err != ESP_OK && err != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "Web server did not initialize: %s", esp_err_to_name(err));
    }

#if defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY
    log_diagnostic_internal_heap("after_web_server");
    ESP_LOGW(TAG, "Wi-Fi + production HTTP diagnostic active; UI, terminal, and sensor workloads are intentionally disabled");
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
#elif defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY
    log_diagnostic_internal_heap("after_web_server");
    ESP_LOGW(TAG, "Wi-Fi + production HTTP + LVGL/Core 1 diagnostic active; terminal and sensor workloads are intentionally disabled");
    ESP_LOGI(TAG, "Waiting %u ms before starting the display/UI task",
             (unsigned)CORE1_STARTUP_DELAY_MS);
    vTaskDelay(pdMS_TO_TICKS(CORE1_STARTUP_DELAY_MS));
    log_diagnostic_internal_heap("before_core1_start");
    const BaseType_t core1_result =
        xTaskCreatePinnedToCore(core1_task, "core1_task", SYS_MON_CORE1_TASK_STACK_SIZE_BYTES, NULL, 8, NULL, 1);
    if (core1_result != pdPASS) {
        ESP_LOGE(TAG, "Could not create diagnostic Core 1 task");
    } else {
        ESP_LOGI(TAG, "Diagnostic Core 1 task created; terminal and sensor workloads remain disabled");
        log_diagnostic_internal_heap("after_core1_task_create");
        for (unsigned sample = 0; sample < 45U; ++sample) {
            log_diagnostic_internal_heap("periodic_after_core1");
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        ESP_LOGI(TAG, "UI-only diagnostic heap sampling complete; continuing idle");
    }
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
#elif defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED
    log_diagnostic_internal_heap("after_web_server");
    ESP_LOGW(TAG, "Waiting %u ms before starting Core 1 so AP+STA and HTTP can settle",
             (unsigned)CORE1_STARTUP_DELAY_MS);
    vTaskDelay(pdMS_TO_TICKS(CORE1_STARTUP_DELAY_MS));
    log_diagnostic_internal_heap("before_core1_start");
    const BaseType_t core1_result =
        xTaskCreatePinnedToCore(core1_task, "core1_task", SYS_MON_CORE1_TASK_STACK_SIZE_BYTES, NULL, 8, NULL, 1);
    if (core1_result != pdPASS) {
        ESP_LOGE(TAG, "Could not create diagnostic Core 1 task");
    } else {
        ESP_LOGI(TAG, "Diagnostic Core 1 task created after Wi-Fi + HTTP startup");
    }
    for (unsigned sample = 0; sample < 45U; ++sample) {
        log_diagnostic_internal_heap("periodic_after_core1");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ESP_LOGI(TAG, "Timed diagnostic heap sampling complete; continuing idle");
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
#else
    /*
     * Production startup order: bring up AP+STA and the HTTP service first,
     * then give the network stack time to settle before initializing the
     * display/LVGL workload on Core 1.
     */
    ESP_LOGI(TAG, "Waiting %u ms before starting the display/UI task",
             (unsigned)CORE1_STARTUP_DELAY_MS);
    vTaskDelay(pdMS_TO_TICKS(CORE1_STARTUP_DELAY_MS));

    const BaseType_t core1_result =
        xTaskCreatePinnedToCore(core1_task, "core1_task", SYS_MON_CORE1_TASK_STACK_SIZE_BYTES, NULL, 8, NULL, 1);
    if (core1_result != pdPASS) {
        ESP_LOGE(TAG, "Could not create Core 1 display/UI task");
    } else {
        ESP_LOGI(TAG, "Core 1 display/UI task created after Wi-Fi + HTTP startup");
    }
#endif

#if defined(SIBOS_CFG_TERMINAL_COMMAND_ENABLE) && SIBOS_CFG_TERMINAL_COMMAND_ENABLE
    err = terminal_command_start();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB Serial/JTAG command console did not start: %s",
                 esp_err_to_name(err));
    }
#endif

#if defined(SIBOS_CFG_TERMINAL_TESTS_AUTO_START) && SIBOS_CFG_TERMINAL_TESTS_AUTO_START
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

#elif defined(SIBOS_CFG_DEVICES_MONITOR_ENABLE) && SIBOS_CFG_DEVICES_MONITOR_ENABLE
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
