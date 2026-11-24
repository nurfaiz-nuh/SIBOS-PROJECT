#include "core1_task.h"

#include <stdint.h>

#include "display_port.h"
#include "lvgl_port.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_ui/screens/ui_hello.h"
#include "lvgl_ui/screens/touch_test.h"
#include "sdkconfig.h"

#if CONFIG_LV_USE_DEMO_BENCHMARK
#include "demos/lv_demos.h"
#endif

static const char *TAG = "core1_task";

// ============================================================
// Display configuration
//
// Change these macros to experiment without rebuilding the whole
// sdkconfig/Kconfig configuration.
// ============================================================

#define DISPLAY_PORT_H_RES 320
#define DISPLAY_PORT_V_RES 240
// BUFFER_COUNTS is Double/Triple buffering and BUFFER_LINES if 240 then RENDER_MODE_FULL
#define DISPLAY_PORT_BUFFER_COUNT 3
#define DISPLAY_PORT_BUFFER_LINES 40
// DISPLAY_PORT_BUFFER_MEMORY_(INTERTAL/PSRAM) and DISPLAY_PORT_RENDER_MODE_(PARTIAL/FULL)
#define DISPLAY_PORT_BUFFER_MEMORY DISPLAY_PORT_BUFFER_MEMORY_INTERNAL
#define DISPLAY_PORT_RENDER_MODE DISPLAY_PORT_RENDER_MODE_PARTIAL

#define DISPLAY_PORT_ROTATION 0
#define DISPLAY_PORT_ENABLE_TOUCH true

static uint32_t lvgl_tick_cb(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void core1_task(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "Core 1 task started");

    /* Initialize LovyanGFX panel hardware before lv_init(), matching the
     * old my_configs / test-lvgl flow. This ensures the XPT2046 touch
     * controller is ready before LVGL starts reading it. */
    lcd_init();

    lv_init();
    lv_tick_set_cb(lvgl_tick_cb);

    display_port_config_t display_config = {};
    display_config.h_res = DISPLAY_PORT_H_RES;
    display_config.v_res = DISPLAY_PORT_V_RES;
    display_config.buffer_lines = DISPLAY_PORT_BUFFER_LINES;
    display_config.buffer_count = DISPLAY_PORT_BUFFER_COUNT;
    display_config.rotation = DISPLAY_PORT_ROTATION;
    display_config.enable_touch = DISPLAY_PORT_ENABLE_TOUCH;
    display_config.buffer_memory = DISPLAY_PORT_BUFFER_MEMORY;
    display_config.render_mode = DISPLAY_PORT_RENDER_MODE;

    lv_display_t *display = display_port_init(&display_config);
    if (display == NULL) {
        ESP_LOGE(TAG, "Display initialization failed");
        vTaskDelete(NULL);
        return;
    }

    // ui_hello_create();
    touch_test_ui_create();
#if CONFIG_LV_USE_DEMO_BENCHMARK
    // lv_demo_benchmark();
#else
    ui_hello_create();
#endif

    ESP_LOGI(TAG, "LVGL loop started");

    while (true) {
        uint32_t delay_ms = lv_timer_handler();

    if (delay_ms < 1) delay_ms = 1;
    else if (delay_ms > 50) delay_ms = 50;
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}
