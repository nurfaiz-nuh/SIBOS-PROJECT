#include "core0_task.h"
#include "core1_task.h"

#include "device_data.h"
#include "device_monitor.h"
#include "telemetry_logger.h"
#include "control_manager.h"
#include "terminal_command.h"
#include "terminal_tests.h"
#include "wifi_manager.h"
#include "web_server.h"
#include "project_config.h"
#if SIBOS_CFG_WEB_SERVER_ENABLE
#include "web_ota.h"
#endif
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <time.h>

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

#if !SIBOS_CFG_DISPLAY_ONLY_TEST_ENABLE
/*
 * The Wi-Fi manager starts AP+STA asynchronously. A fixed delay from
 * wifi_manager_init() is not enough: station association and DHCP can still
 * be in progress when the display/LVGL task starts. In AP+STA mode, let the
 * radio settle first so the AP does not have to absorb another heavy startup
 * workload while its shared channel is changing.
 *
 * The wait is bounded. A missing/unavailable STA must never prevent the UI
 * from starting; the recovery AP remains available in that case.
 */
#define CORE1_WIFI_MIN_SETTLE_MS       2500U
#define CORE1_WIFI_READY_TIMEOUT_MS    8000U
#define CORE1_WIFI_CONNECTED_GRACE_MS   500U
#define CORE1_WIFI_STATUS_POLL_MS       100U

static void wait_for_wifi_startup_before_ui(void)
{
    const TickType_t start_tick = xTaskGetTickCount();
    const TickType_t min_settle_ticks =
        pdMS_TO_TICKS(CORE1_WIFI_MIN_SETTLE_MS);
    const TickType_t timeout_ticks =
        pdMS_TO_TICKS(CORE1_WIFI_READY_TIMEOUT_MS);
    const TickType_t poll_ticks =
        pdMS_TO_TICKS(CORE1_WIFI_STATUS_POLL_MS);

    wifi_manager_status_t status = {0};
    bool status_valid = false;
    bool timed_out = false;

    while (true) {
        status_valid = (wifi_manager_get_status(&status) == ESP_OK);
        const TickType_t elapsed_ticks = xTaskGetTickCount() - start_tick;

        const bool station_ready =
            status_valid && status.state == WIFI_MANAGER_STATE_CONNECTED;
        const bool no_station_pending =
            status_valid &&
            status.state == WIFI_MANAGER_STATE_DISCONNECTED &&
            status.ap_active && status.ssid[0] == '\0';
        const bool radio_unavailable =
            status_valid &&
            (status.state == WIFI_MANAGER_STATE_DISABLED ||
             status.state == WIFI_MANAGER_STATE_FAILED);

        if (elapsed_ticks >= min_settle_ticks &&
            (station_ready || no_station_pending || radio_unavailable)) {
            break;
        }

        if (elapsed_ticks >= timeout_ticks) {
            timed_out = true;
            break;
        }

        vTaskDelay(poll_ticks > 0 ? poll_ticks : 1);
    }

    if (status_valid && status.state == WIFI_MANAGER_STATE_CONNECTED) {
        /* Allow the AP+STA channel and DHCP state to remain stable briefly. */
        vTaskDelay(pdMS_TO_TICKS(CORE1_WIFI_CONNECTED_GRACE_MS));
        ESP_LOGI(TAG,
                 "Wi-Fi is ready (STA=%s, IP=%s); starting display/UI",
                 status.ssid, status.ip_address);
    } else if (timed_out) {
        ESP_LOGW(TAG,
                 "Wi-Fi startup wait reached %u ms (state=%d, AP=%s, STA=%s); "
                 "starting display/UI while station retries continue",
                 (unsigned)CORE1_WIFI_READY_TIMEOUT_MS,
                 status_valid ? (int)status.state : -1,
                 status_valid && status.ap_active ? "active" : "unavailable",
                 status_valid && status.ssid[0] != '\0' ? status.ssid : "none");
    } else {
        ESP_LOGI(TAG,
                 "Recovery AP has settled (STA is not required); starting display/UI");
    }
}
#endif /* !SIBOS_CFG_DISPLAY_ONLY_TEST_ENABLE */

void core0_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Core 0 task started");

    /*
     * The first esp_ota_get_running_partition() call resolves the running
     * image through the ESP-MMU and lazily allocates its libc mutex. Prime
     * that cache here, before LVGL creates its widget tree on Core 1 and
     * consumes internal heap needed by FreeRTOS mutex allocation.
     */
    const esp_partition_t *running_partition = esp_ota_get_running_partition();
    const esp_partition_t *update_partition =
        esp_ota_get_next_update_partition(running_partition);
    ESP_LOGI(TAG, "OTA partition metadata primed: running=%s update=%s",
             running_partition != NULL ? running_partition->label : "unknown",
             update_partition != NULL ? update_partition->label : "unavailable");

#if SIBOS_CFG_DISPLAY_ONLY_TEST_ENABLE
    /* Display-only path: no storage, GPIO control, sensors, Wi-Fi, HTTP,
     * telemetry or terminal initialization. Only software data + display. */
    (void)time(NULL);
    esp_err_t display_data_error = device_data_init(8);
    if (display_data_error != ESP_OK && display_data_error != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "Display-only device-data queue unavailable: %s",
                 esp_err_to_name(display_data_error));
    }
    const BaseType_t display_task_result =
        xTaskCreatePinnedToCore(core1_task, "core1_task",
                                SYS_MON_CORE1_TASK_STACK_SIZE_BYTES, NULL, 8, NULL, 1);
    if (display_task_result == pdPASS) {
        ESP_LOGI(TAG, "Display-only Core 1 task created immediately; optional services remain disabled");
    } else {
        ESP_LOGE(TAG, "Could not create display-only Core 1 task");
    }
    vTaskDelete(NULL);
    return;
#else
#if defined(CONFIG_SIBOS_DISPLAY_STARTUP_EARLY) && CONFIG_SIBOS_DISPLAY_STARTUP_EARLY
    /*
     * ESP-IDF lazily allocates the libc timekeeping mutex on the first time()
     * call. The RTC editor uses time() while constructing the initial UI;
     * prime the mutex now, before LVGL's widget tree consumes internal RAM.
     * This keeps early-display startup from hitting a late mutex-allocation
     * failure on the memory-constrained virtual profile.
     */
    (void)time(NULL);
    ESP_LOGI(TAG, "Libc timekeeping initialized before early display startup");
#endif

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

    /*
     * A service-free QEMU profile does not need Wi-Fi/peripheral startup to
     * finish before the UI can run. Start Core 1 now so the virtual panel is
     * brought up as soon as the shared device-data queue is available.
     * Keep the effective feature checks as a guard for macro-mode builds.
     */
    bool core1_started_early = false;
#if defined(CONFIG_SIBOS_DISPLAY_STARTUP_EARLY) && CONFIG_SIBOS_DISPLAY_STARTUP_EARLY
    if (!SIBOS_CFG_WIFI_MANAGER_ENABLE && !SIBOS_CFG_DEVICES_ENABLE) {
        const BaseType_t core1_result =
            xTaskCreatePinnedToCore(core1_task, "core1_task", SYS_MON_CORE1_TASK_STACK_SIZE_BYTES, NULL, 8, NULL, 1);
        if (core1_result == pdPASS) {
            core1_started_early = true;
            ESP_LOGI(TAG, "Core 1 display/UI task created immediately (optional services are disabled)");
        } else {
            ESP_LOGE(TAG, "Could not create early Core 1 display/UI task; falling back to normal startup order");
        }
    }
#endif

    /* Wi-Fi owns its own event task; initialize it on Core 0, not LVGL Core 1. */
#if (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED)
    log_diagnostic_internal_heap("before_wifi_manager");
#endif
    err = wifi_manager_init();
#if SIBOS_CFG_WEB_SERVER_ENABLE
    bool ota_core0_services_ready = (err == ESP_OK);
#endif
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
#if SIBOS_CFG_WEB_SERVER_ENABLE
    ota_core0_services_ready = ota_core0_services_ready && (err == ESP_OK);
    web_ota_startup_report_core0_ready(ota_core0_services_ready);
#endif

#if defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY
    log_diagnostic_internal_heap("after_web_server");
    ESP_LOGW(TAG, "Wi-Fi + production HTTP diagnostic active; UI, terminal, and sensor workloads are intentionally disabled");
#if SIBOS_CFG_WEB_SERVER_ENABLE
    web_ota_startup_report_ui_ready(false);
#endif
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
    if (!core1_started_early) {
        /*
         * Physical-board startup order: bring up AP+STA and HTTP, then wait
         * for the station to obtain an IP (or a bounded timeout) before LVGL.
         */
        wait_for_wifi_startup_before_ui();

        const BaseType_t core1_result =
            xTaskCreatePinnedToCore(core1_task, "core1_task", SYS_MON_CORE1_TASK_STACK_SIZE_BYTES, NULL, 8, NULL, 1);
        if (core1_result != pdPASS) {
            ESP_LOGE(TAG, "Could not create Core 1 display/UI task");
#if SIBOS_CFG_WEB_SERVER_ENABLE
            web_ota_startup_report_ui_ready(false);
#endif
        } else {
            ESP_LOGI(TAG, "Core 1 display/UI task created after Wi-Fi + HTTP startup");
        }
    } else {
        ESP_LOGI(TAG, "Continuing Core 0 service startup; display/UI is already running on Core 1");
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

#elif (defined(SIBOS_CFG_DEVICES_MONITOR_ENABLE) && SIBOS_CFG_DEVICES_MONITOR_ENABLE) || \
      (defined(SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE) && SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE)
    device_monitor_config_t config = device_monitor_default_config();
    err = device_monitor_init(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Device monitor configuration failed: %s", esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Independent device monitoring started (poll=%lu ms)",
             (unsigned long)config.poll_interval_ms);

#if SIBOS_CFG_STORAGE_TELEMETRY_ENABLE
    const esp_err_t telemetry_error = telemetry_logger_start();
    if (telemetry_error == ESP_OK) {
        ESP_LOGI(TAG, "SD telemetry logging enabled");
    } else {
        ESP_LOGW(TAG, "SD telemetry logging did not start: %s",
                 esp_err_to_name(telemetry_error));
    }
#endif

    /* Each enabled device retries independently; no sensor gates the others.
     * The telemetry path receives a copy of each published snapshot; its
     * lower-priority worker performs all SD-card I/O outside this poll loop. */
    while (true) {
        err = device_monitor_poll_once();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Device snapshot publish failed: %s", esp_err_to_name(err));
        }
#if SIBOS_CFG_STORAGE_TELEMETRY_ENABLE
        else {
            device_data_snapshot_t telemetry_snapshot;
            if (device_data_get_snapshot(&telemetry_snapshot, 0) == ESP_OK) {
                (void)telemetry_logger_submit(&telemetry_snapshot);
            }
        }
#endif
        vTaskDelay(pdMS_TO_TICKS(config.poll_interval_ms));
    }

#else
    ESP_LOGI(TAG, "Device monitor and automatic terminal tests are disabled");
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
#endif /* normal startup path */
#endif /* !SIBOS_CFG_DISPLAY_ONLY_TEST_ENABLE */
}
