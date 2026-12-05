#include "core0_task.h"
#include "core1_task.h"

#include "esp_log.h"
#include "project_config.h"
#include "sys_mon.h"
#include "terminal_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "main";

extern "C" void app_main(void)
{
    /* Start the normal ESP_LOG capture before application startup messages.
     * ROM and bootloader output remains outside the browser log stream. */
    (void)terminal_log_capture_init();
    ESP_LOGI(TAG, "Starting lvgl_wifi");

#if defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_ONLY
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
