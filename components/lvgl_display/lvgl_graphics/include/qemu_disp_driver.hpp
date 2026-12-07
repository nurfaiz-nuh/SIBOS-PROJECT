#ifndef QEMU_DISP_DRIVER_HPP
#define QEMU_DISP_DRIVER_HPP

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the LovyanGFX display hardware (panel + backlight).
 *
 * For QEMU backend this is a no-op since there's no physical hardware.
 */
void lcd_init(void);

/**
 * @brief Initializes the QEMU virtual RGB panel and registers it with LVGL.
 *
 * Creates the QEMU panel, an LVGL display, allocates double-buffered draw
 * buffers, and installs a flush callback that draws through the esp_lcd
 * panel API.
 *
 * @param h_res Horizontal resolution in pixels.
 * @param v_res Vertical resolution in pixels.
 * @return LVGL display handle, or NULL on failure.
 */
lv_display_t *qemu_disp_driver_init(uint16_t h_res, uint16_t v_res);

esp_err_t qemu_disp_driver_set_power_save(bool enabled);

#ifdef __cplusplus
}
#endif

#endif // QEMU_DISP_DRIVER_HPP
