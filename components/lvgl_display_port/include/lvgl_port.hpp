#ifndef LVGL_PORT_H_
#define LVGL_PORT_H_

#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the LovyanGFX display hardware (panel + backlight).
 *
 * Calls LGFX::init() on the global LGFX instance so the panel is ready
 * before LVGL starts drawing.
 */
void lcd_init(void);

/**
 * @brief Register the display flush callback to the LVGL display instance.
 *
 * Uses the my_configs-style custom flush callback: startWrite() /
 * setAddrWindow() / writePixels() / endWrite() on the global LGFX instance.
 */
void lvgl_port_register_disp_flush(lv_display_t *disp);

/**
 * @brief Initialize and register the touchscreen input device to LVGL.
 * @return Pointer to the created lv_indev_t instance.
 */
lv_indev_t *lvgl_port_register_touchpad(void);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_PORT_H_ */
