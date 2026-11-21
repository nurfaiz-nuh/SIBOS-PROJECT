#include "core0_task.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "core0_task";

void core0_task(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "Core 0 task started");

    while (true) {
        /* Placeholder for Wi-Fi and other non-LVGL application work. */
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
