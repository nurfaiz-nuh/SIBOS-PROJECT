#include "qemu_disp_driver.hpp"

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lcd_qemu_rgb.h"
#include "esp_lcd_panel_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "qemu_disp";

// FPS cap for legacy mode (~13 FPS = ~77ms per frame)
#if CONFIG_DISPLAY_PORT_LEGACY_FPS_CAP
static uint32_t s_last_flush_time = 0;
static const uint32_t LEGACY_MIN_FLUSH_INTERVAL_MS = 77;  // ~13 FPS
#endif

static void qemu_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)lv_display_get_driver_data(disp);

    /* The esp_lcd panel API uses exclusive end coordinates. */
    esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, px_map);

#if CONFIG_DISPLAY_PORT_LEGACY_FPS_CAP
    // Cap framerate to ~13 FPS to mimic old test-lvgl baseline
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    uint32_t elapsed = now - s_last_flush_time;
    if (elapsed < LEGACY_MIN_FLUSH_INTERVAL_MS) {
        vTaskDelay(pdMS_TO_TICKS(LEGACY_MIN_FLUSH_INTERVAL_MS - elapsed));
    }
    s_last_flush_time = xTaskGetTickCount() * portTICK_PERIOD_MS;
#endif

    lv_display_flush_ready(disp);
}

// QEMU lcd_init() - no-op for QEMU backend (no physical hardware to init)
void lcd_init(void)
{
    /* No hardware initialization needed for QEMU */
}

lv_display_t *qemu_disp_driver_init(uint16_t h_res, uint16_t v_res)
{
    ESP_LOGI(TAG, "Initializing QEMU Virtual RGB Panel (%dx%d)...", h_res, v_res);

    // Configure QEMU virtual RGB panel
    const esp_lcd_rgb_qemu_config_t qemu_panel_config = {
        .width = h_res,
        .height = v_res,
        .bpp = RGB_QEMU_BPP_16,
    };

    // Create QEMU panel
    esp_lcd_panel_handle_t panel_handle = NULL;

    esp_err_t err = esp_lcd_new_rgb_qemu(&qemu_panel_config, &panel_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create QEMU RGB panel: %s", esp_err_to_name(err));
        return NULL;
    }

    err = esp_lcd_panel_reset(panel_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Panel reset failed: %s", esp_err_to_name(err));
        return NULL;
    }

    err = esp_lcd_panel_init(panel_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Panel initialization failed: %s", esp_err_to_name(err));
        return NULL;
    }

    // Create LVGL display
    lv_display_t *disp = lv_display_create(h_res, v_res);
    if (disp == NULL) {
        ESP_LOGE(TAG, "Failed to create LVGL display");
        return NULL;
    }

    lv_display_set_driver_data(disp, panel_handle);
    lv_display_set_flush_cb(disp, qemu_flush_cb);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);

    // Allocate two draw buffers (double buffering)
    const uint32_t buffer_size = h_res * 40 * 2; // 40 lines * 2 bytes per pixel
    void *buf1 = heap_caps_malloc(buffer_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    void *buf2 = heap_caps_malloc(buffer_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);

    if (buf1 == NULL || buf2 == NULL) {
        ESP_LOGE(TAG, "Failed to allocate draw buffers");
        if (buf1) heap_caps_free(buf1);
        if (buf2) heap_caps_free(buf2);
        lv_display_delete(disp);
        return NULL;
    }

    lv_display_set_buffers(disp, buf1, buf2, buffer_size, LV_DISPLAY_RENDER_MODE_PARTIAL);

    ESP_LOGI(TAG, "QEMU display initialized successfully");
    return disp;
}
