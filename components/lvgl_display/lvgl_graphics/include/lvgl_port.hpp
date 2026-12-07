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

/** Put the ILI9341 controller into/out of sleep without releasing touch input. */
void lvgl_port_set_power_save(bool enabled);

/**
 * @brief Register the display flush callback to the LVGL display instance.
 *
 * Uses the my_configs-style custom flush callback: startWrite() /
 * setAddrWindow() / writePixels() / endWrite() on the global LGFX instance.
 */
void lvgl_port_register_disp_flush(lv_display_t *disp);

/**
 * @brief Timing counters collected by the LovyanGFX LVGL callbacks.
 *
 * Counters are reset/read by the LVGL owner task; no locking is required.
 */
typedef struct {
    uint32_t flush_count;
    uint64_t flush_pixels;
    uint32_t flush_full_screen_count;
    uint32_t flush_large_area_count;
    uint32_t flush_max_area_width;
    uint32_t flush_max_area_height;
    uint64_t flush_max_area_pixels;
    uint64_t flush_total_us;
    uint64_t flush_max_us;
    uint64_t convert_total_us;
    uint64_t write_total_us;
    uint64_t end_write_total_us;
    uint32_t touch_read_count;
    uint64_t touch_total_us;
    uint64_t touch_max_us;
} lvgl_port_perf_stats_t;

/** Reset callback timing counters before one lv_timer_handler() call. */
void lvgl_port_perf_reset(void);

/** Copy callback timing counters after one lv_timer_handler() call. */
void lvgl_port_perf_get_stats(lvgl_port_perf_stats_t *stats);

/** Reset the lightweight LVGL draw/wait profiler at login start. */
void lvgl_port_profile_reset(void);

/** Log accumulated LVGL draw/wait profile data after login completes. */
void lvgl_port_profile_report(void);

/**
 * @brief Initialize and register the touchscreen input device to LVGL.
 * @return Pointer to the created lv_indev_t instance.
 */
lv_indev_t *lvgl_port_register_touchpad(void);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_PORT_H_ */
