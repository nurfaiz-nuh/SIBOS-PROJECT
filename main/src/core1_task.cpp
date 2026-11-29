#include "core1_task.h"

#include <stdint.h>

#include "device_data.h"
#include "display_port.h"
#include "graphics_tests.h"
#include "lvgl_port.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_master.h"
#include "terminal_command.h"
#include "sdkconfig.h"

#include "color_test.h"

static const char *TAG = "core1_task";

// ============================================================
// Display configuration
// ============================================================
// Keep these values aligned with the display backend's configured panel.
// Graphics tests use the actual lv_display resolution, not their own
// duplicated constants.
#define DISPLAY_PORT_H_RES CONFIG_DISPLAY_PORT_H_RES
#define DISPLAY_PORT_V_RES CONFIG_DISPLAY_PORT_V_RES
#define DISPLAY_PORT_BUFFER_COUNT 3
#define DISPLAY_PORT_BUFFER_LINES 40
#define DISPLAY_PORT_BUFFER_MEMORY DISPLAY_PORT_BUFFER_MEMORY_PSRAM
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
        /* Keep servicing Core 1 command requests so 'disp check' can report
         * the initialization failure rather than timing out. */
        while (true) {
            terminal_command_core1_poll(false, 0, 0);
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }

#if defined(CONFIG_GRAPHICS_TESTS_AUTO_START) && CONFIG_GRAPHICS_TESTS_AUTO_START
    esp_err_t test_err = graphics_tests_start(display);
    if (test_err != ESP_OK) {
        ESP_LOGE(TAG, "Graphics test launcher failed: %s", esp_err_to_name(test_err));
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "Graphics test launcher started");
#else
    lvgl_master_create();
    // color_test_start(display);
    ESP_LOGI(TAG, "Application UI started");
#endif

    /*
     * Queue receive is non-blocking: LVGL must never wait for sensor polling.
     * This queue is single-consumer; use device_data_get_snapshot() for direct
     * latest-value reads from either core.
     */
    device_data_snapshot_t queued_snapshot = {};
    while (true) {
        bool received_snapshot = false;
        while (device_data_receive(&queued_snapshot, 0) == ESP_OK) {
            received_snapshot = true;
        }
#if !defined(CONFIG_GRAPHICS_TESTS_AUTO_START) || !CONFIG_GRAPHICS_TESTS_AUTO_START
        if (received_snapshot) {
            lvgl_master_set_device_snapshot(&queued_snapshot);
        }
#endif

        /* Core 1 owns Display/LVGL and services optional Core 1 data requests. */
        terminal_command_core1_poll(true, DISPLAY_PORT_H_RES, DISPLAY_PORT_V_RES);

        uint32_t delay_ms = lv_timer_handler();
        if (delay_ms < 1) delay_ms = 1;
        else if (delay_ms > 50) delay_ms = 50;
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}
