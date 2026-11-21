#include "display_port_qemu.h"

#include "esp_lcd_panel_ops.h"
#include "esp_lcd_qemu_rgb.h"
#include "esp_log.h"
#include "lvgl_buffer.h"

static const char *TAG = "display_port_qemu";

static void qemu_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)lv_display_get_driver_data(disp);

    /* The esp_lcd panel API uses exclusive end coordinates. */
    esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, px_map);
    lv_display_flush_ready(disp);
}

lv_display_t *display_port_qemu_init(const display_port_config_t *config)
{
    if (config == NULL || config->h_res == 0 || config->v_res == 0) {
        ESP_LOGE(TAG, "Invalid QEMU display configuration");
        return NULL;
    }

    if (config->rotation != 0) {
        ESP_LOGW(TAG, "QEMU panel only supports rotation 0, ignoring rotation %u",
                 config->rotation);
    }

    ESP_LOGI(TAG, "Initializing QEMU RGB panel (%ux%u)", config->h_res, config->v_res);

    const esp_lcd_rgb_qemu_config_t panel_config = {
        .width = config->h_res,
        .height = config->v_res,
        .bpp = RGB_QEMU_BPP_16,
    };

    esp_lcd_panel_handle_t panel = NULL;
    esp_err_t err = esp_lcd_new_rgb_qemu(&panel_config, &panel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create QEMU RGB panel: %s", esp_err_to_name(err));
        return NULL;
    }

    err = esp_lcd_panel_reset(panel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "QEMU panel reset failed: %s", esp_err_to_name(err));
        return NULL;
    }

    err = esp_lcd_panel_init(panel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "QEMU panel init failed: %s", esp_err_to_name(err));
        return NULL;
    }

    lv_display_t *disp = lv_display_create(config->h_res, config->v_res);
    if (disp == NULL) {
        ESP_LOGE(TAG, "Failed to create LVGL display");
        return NULL;
    }

    lv_display_set_driver_data(disp, panel);
    lv_display_set_flush_cb(disp, qemu_flush_cb);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);

    const lvgl_buffer_config_t buffer_config = {
        .h_res = config->h_res,
        .v_res = config->v_res,
        .lines = config->buffer_lines,
        .count = config->buffer_count,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .memory = config->buffer_memory,
        .render_mode = config->render_mode,
    };

    lvgl_buffer_set_t *buffers = lvgl_buffer_set_create(&buffer_config);
    if (buffers == NULL) {
        ESP_LOGE(TAG, "Failed to create LVGL draw buffers");
        lv_display_delete(disp);
        return NULL;
    }

    lvgl_buffer_set_apply(disp, buffers);
    lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_0);

    ESP_LOGI(TAG, "QEMU display ready");
    return disp;
}
