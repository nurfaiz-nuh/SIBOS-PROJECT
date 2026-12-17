#include "core0_task.h"
#include "core1_task.h"

#include "esp_log.h"
#include "project_config.h"
#if SIBOS_CFG_WEB_SERVER_ENABLE
#include "web_ota.h"
#endif
#include "storage_manager.h"
#if SIBOS_CFG_STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT
#include "esp_heap_caps.h"
#endif
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
#include "sd_card.h"
#endif
#include "sys_mon.h"
#include "terminal_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "main";

#if SIBOS_CFG_STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT
static void log_sd_early_diag_heap(const char *stage)
{
    const uint32_t dma_caps = MALLOC_CAP_DMA;
    const uint32_t internal_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG,
             "SD EARLY DIAG %s: DMA free=%u largest=%u minimum=%u; "
             "internal free=%u largest=%u",
             stage,
             (unsigned)heap_caps_get_free_size(dma_caps),
             (unsigned)heap_caps_get_largest_free_block(dma_caps),
             (unsigned)heap_caps_get_minimum_free_size(dma_caps),
             (unsigned)heap_caps_get_free_size(internal_caps),
             (unsigned)heap_caps_get_largest_free_block(internal_caps));
}

static void enable_sd_early_diag_logs(void)
{
    /* These component logs expose the exact command that times out. */
    esp_log_level_set("sdmmc_init", ESP_LOG_DEBUG);
    esp_log_level_set("sdmmc_cmd", ESP_LOG_VERBOSE);
    esp_log_level_set("sdspi_host", ESP_LOG_VERBOSE);
    esp_log_level_set("sdmmc_req", ESP_LOG_DEBUG);
    esp_log_level_set("vfs_fat_sdmmc", ESP_LOG_DEBUG);
}
#endif

extern "C" void app_main(void)
{
    ESP_LOGI(TAG, "Starting lvgl_wifi");

#if SIBOS_CFG_DISPLAY_ONLY_TEST_ENABLE
    ESP_LOGW(TAG, "DISPLAY-ONLY TEST: skipping storage, log capture and optional services");
#else
    /* Start application log capture before initializing shared services. */
    (void)terminal_log_capture_init();

#if SIBOS_CFG_WEB_SERVER_ENABLE
    /* Detect the first boot of a new OTA image before startup services run. */
    const esp_err_t ota_monitor_error = web_ota_startup_monitor_start();
    if (ota_monitor_error != ESP_OK && ota_monitor_error != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "OTA startup validation monitor did not start: %s",
                 esp_err_to_name(ota_monitor_error));
    }
#endif

    /* Initialize shared internal-flash/SD infrastructure before any storage users. */
    const esp_err_t storage_init_error = storage_manager_init();
    if (storage_init_error != ESP_OK) {
        ESP_LOGE(TAG, "Storage manager initialization failed: %s",
                 esp_err_to_name(storage_init_error));
    }
#if SIBOS_CFG_WEB_SERVER_ENABLE
    web_ota_startup_report_storage_ready(
        storage_init_error == ESP_OK && storage_manager_flash_is_mounted());
#endif

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    /* Reserve the SD sector bounce buffer in DMA-capable PSRAM, preserving internal DMA RAM for Wi-Fi. */
    const esp_err_t sd_dma_prepare_error = sd_card_prepare();
    if (sd_dma_prepare_error != ESP_OK) {
        ESP_LOGE(TAG, "Early SD DMA buffer reservation failed: %s",
                 esp_err_to_name(sd_dma_prepare_error));
    }
#if !SIBOS_CFG_STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT
    /*
     * Mount while internal DMA RAM is still plentiful, before Wi-Fi/HTTP/LVGL
     * allocate their runtime buffers and task stacks. This is a normal mount
     * attempt: failures retain the storage manager's ordinary retry schedule.
     */
    if (storage_init_error == ESP_OK && sd_dma_prepare_error == ESP_OK) {
        const esp_err_t sd_boot_mount_error = storage_manager_sd_ensure_mounted();
        if (sd_boot_mount_error == ESP_OK) {
            ESP_LOGI(TAG, "SD card mounted during pre-network startup");
        } else {
            ESP_LOGW(TAG,
                     "Pre-network SD mount was unavailable (%s); normal retries remain enabled",
                     esp_err_to_name(sd_boot_mount_error));
        }
    }
#endif
#endif

#if SIBOS_CFG_STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT
    enable_sd_early_diag_logs();
    log_sd_early_diag_heap("before mount (Wi-Fi/HTTP/LVGL/device monitor not started)");
    const esp_err_t sd_early_mount_error = storage_manager_sd_early_mount();
    ESP_LOGI(TAG, "SD EARLY DIAG RESULT: %s; mounted=%s",
             esp_err_to_name(sd_early_mount_error),
             storage_manager_sd_is_mounted() ? "yes" : "no");
    log_sd_early_diag_heap("after early mount attempt");
#endif /* SIBOS_CFG_STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT */
#endif /* !SIBOS_CFG_DISPLAY_ONLY_TEST_ENABLE */

#if SIBOS_CFG_DISPLAY_ONLY_TEST_ENABLE
    ESP_LOGI(TAG, "Starting display-only Core 1 task immediately (no service settling delay)");
    xTaskCreatePinnedToCore(core0_task, "core0_task", SYS_MON_CORE0_TASK_STACK_SIZE_BYTES, NULL, 5, NULL, 0);
#elif defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY
    ESP_LOGW(TAG, "Starting diagnostic: Core 0 Wi-Fi manager + HTTP server only");
    xTaskCreatePinnedToCore(core0_task, "core0_task", SYS_MON_CORE0_TASK_STACK_SIZE_BYTES, NULL, 5, NULL, 0);
#elif defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY
    ESP_LOGW(TAG, "Starting diagnostic: production Wi-Fi + HTTP; Core 1 UI starts after network initialization");
    /* core0_task creates Core 1 after Wi-Fi/HTTP startup and the settling delay. */
    xTaskCreatePinnedToCore(core0_task, "core0_task", SYS_MON_CORE0_TASK_STACK_SIZE_BYTES, NULL, 5, NULL, 0);
#elif defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED
    ESP_LOGW(TAG, "Starting diagnostic: production Wi-Fi + HTTP first; LVGL/Core 1 starts afterward");
    xTaskCreatePinnedToCore(core0_task, "core0_task", SYS_MON_CORE0_TASK_STACK_SIZE_BYTES, NULL, 5, NULL, 0);
#else
    /*
     * Core 0 initializes Wi-Fi and HTTP before creating the display task.
     * This keeps radio/network startup from overlapping LVGL/display startup.
     */
    xTaskCreatePinnedToCore(core0_task, "core0_task", SYS_MON_CORE0_TASK_STACK_SIZE_BYTES, NULL, 5, NULL, 0);
#endif
}
