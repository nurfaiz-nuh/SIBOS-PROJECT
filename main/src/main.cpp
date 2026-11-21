#include "core0_task.h"
#include "core1_task.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "main";

extern "C" void app_main(void)
{
    ESP_LOGI(TAG, "Starting lvgl_wifi");

    xTaskCreatePinnedToCore(core0_task, "core0_task", 4096, NULL, 5, NULL, 0);
    xTaskCreatePinnedToCore(core1_task, "core1_task", 16384, NULL, 5, NULL, 1);
}
