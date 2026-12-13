#include "display_port.h"

#include "esp_log.h"
#include "sdkconfig.h"
#if CONFIG_DISPLAY_PORT_BACKEND_LGFX
#include "lgfx_config.hpp"
#endif

#if CONFIG_DISPLAY_PORT_BACKEND_QEMU
#include "qemu_disp_driver.hpp"
#include "qemu_mouse_input.hpp"
#include "lvgl_buffer_init.hpp"
#elif CONFIG_DISPLAY_PORT_BACKEND_LGFX
#include "lvgl_port.hpp"
#include "lvgl_buffer_init.hpp"
#endif

static const char *TAG = "display_port";

esp_err_t display_port_set_power_save(bool enabled)
{
#if CONFIG_DISPLAY_PORT_BACKEND_QEMU
    return qemu_disp_driver_set_power_save(enabled);
#elif CONFIG_DISPLAY_PORT_BACKEND_LGFX
    lvgl_port_set_power_save(enabled);
    return ESP_OK;
#else
    (void)enabled;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t display_port_read_pixel_rgb(uint16_t x, uint16_t y, uint8_t *red, uint8_t *green, uint8_t *blue)
{
    if (red == NULL || green == NULL || blue == NULL) return ESP_ERR_INVALID_ARG;
#if CONFIG_DISPLAY_PORT_BACKEND_LGFX
    const auto pixel = lcd.readPixelRGB(x, y);
    *red = pixel.r; *green = pixel.g; *blue = pixel.b;
    return ESP_OK;
#else
    (void)x; (void)y;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

lv_display_t *display_port_init(const display_port_config_t *config)
{
    if (config == NULL) {
        ESP_LOGE(TAG, "Display configuration is NULL");
        return NULL;
    }

#if CONFIG_DISPLAY_PORT_BACKEND_QEMU
    ESP_LOGI(TAG, "Using QEMU display backend");

    /* QEMU lcd_init() is a no-op (hardware not needed) */
    lcd_init();

    lv_display_t *disp = qemu_disp_driver_init(config->h_res, config->v_res);
    if (disp == NULL) {
        return NULL;
    }

    /* The QEMU RGB panel is display-only. Register a host-mouse bridge as an
     * LVGL pointer device when touch input is enabled in the app config. */
    if (config->enable_touch &&
        !qemu_mouse_input_init(disp, config->h_res, config->v_res)) {
        ESP_LOGW(TAG, "QEMU mouse input could not be initialized; display remains usable");
    }

    return disp;

#elif CONFIG_DISPLAY_PORT_BACKEND_LGFX
    ESP_LOGI(TAG, "Using LovyanGFX display backend");

    /*
     * core1_task initializes the physical panel once before lv_init().
     * Keep this function focused on LVGL display/buffer registration.
     */
    lv_display_t *disp = NULL;

    if (config->buffer_count == 2) {
        disp = lvgl_init_double_runtime(
            config->h_res,
            config->v_res,
            config->buffer_lines,
            config->buffer_count,
            static_cast<lvgl_buffer_memory>(config->buffer_memory),
            static_cast<lvgl_render_mode>(config->render_mode)
        );
    } else if (config->buffer_count == 3) {
        disp = lvgl_init_triple_runtime(
            config->h_res,
            config->v_res,
            config->buffer_lines,
            config->buffer_count,
            static_cast<lvgl_buffer_memory>(config->buffer_memory),
            static_cast<lvgl_render_mode>(config->render_mode)
        );
    } else {
        ESP_LOGE(TAG, "Unsupported buffer count: %u (expected 2 or 3)",
                 config->buffer_count);
        return NULL;
    }

    if (disp == NULL) {
        ESP_LOGE(TAG, "Failed to create LVGL display");
        return NULL;
    }

    /* Register the my_configs-style custom flush callback. */
    lvgl_port_register_disp_flush(disp);

    /* Register touch input device if enabled. */
    if (config->enable_touch) {
        lvgl_port_register_touchpad();
    }

    if (config->rotation > 3) {
        ESP_LOGW(TAG, "Invalid rotation %u, using rotation 0", config->rotation);
    }

    lv_display_set_rotation(disp, (lv_display_rotation_t)(config->rotation & 0x03));

    ESP_LOGI(TAG, "LovyanGFX display ready (rotation %u, touch %s)",
             config->rotation & 0x03, config->enable_touch ? "enabled" : "disabled");

    return disp;

#else
    ESP_LOGE(TAG, "No display backend selected in Kconfig");
    return NULL;
#endif
}
