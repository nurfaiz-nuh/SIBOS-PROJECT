#include "display_port_lgfx.h"

#include "esp_log.h"
#include "lvgl.h"
#include "lvgl_buffer.h"

static const char *TAG = "display_port_lgfx";

lv_display_t *display_port_lgfx_init(const display_port_config_t *config)
{
    if (config == NULL || config->h_res == 0 || config->v_res == 0) {
        ESP_LOGE(TAG, "Invalid LovyanGFX display configuration");
        return NULL;
    }

    ESP_LOGI(TAG, "Initializing LovyanGFX display (%ux%u)", config->h_res, config->v_res);

    const lvgl_buffer_config_t buffer_config = {
        .h_res = config->h_res,
        .v_res = config->v_res,
        .lines = config->buffer_lines,
        .count = config->buffer_count,
        .color_format = LV_COLOR_FORMAT_RGB565_SWAPPED,
        .memory = config->buffer_memory,
        .render_mode = config->render_mode,
    };

    lvgl_buffer_set_t *buffers = lvgl_buffer_set_create(&buffer_config);
    if (buffers == NULL) {
        ESP_LOGE(TAG, "Failed to create LVGL draw buffers");
        return NULL;
    }

    /*
     * The official driver initializes the panel, sets the RGB565_SWAPPED color
     * format, registers the touch device and installs its flush callback.
     * It starts with a single partial buffer, so the buffer set is applied
     * again afterwards to enable double/triple buffering and the requested
     * render mode.
     */
    lv_display_t *disp = lv_lovyan_gfx_create(config->h_res, config->v_res,
                                              buffers->buf[0], buffers->size,
                                              config->enable_touch);
    if (disp == NULL) {
        ESP_LOGE(TAG, "Failed to create LVGL LovyanGFX display");
        lvgl_buffer_set_free(buffers);
        return NULL;
    }

    lvgl_buffer_set_apply(disp, buffers);

    if (config->rotation > 3) {
        ESP_LOGW(TAG, "Invalid rotation %u, using rotation 0", config->rotation);
    }

    lv_display_set_rotation(disp, (lv_display_rotation_t)(config->rotation & 0x03));

    ESP_LOGI(TAG, "LovyanGFX display ready (rotation %u, touch %s)",
             config->rotation & 0x03, config->enable_touch ? "enabled" : "disabled");

    return disp;
}
