#ifndef LVGL_BUFFER_INIT_HPP_
#define LVGL_BUFFER_INIT_HPP_

#pragma once
#include "project_config.h"

#include "lvgl.h"
#include "sdkconfig.h"

#include <stdint.h>

namespace LVGL_Config
{
    // Resolution
    constexpr uint32_t LCD_H_RES = 320;
    constexpr uint32_t LCD_V_RES = 240;
#if SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
#if CONFIG_DISPLAY_PORT_BACKEND_QEMU
    constexpr uint32_t LCD_BYTES_PER_PIXEL = 4; // ARGB8888
#else
    constexpr uint32_t LCD_BYTES_PER_PIXEL = 3; // RGB888 draw buffer
#endif
#else
    constexpr uint32_t LCD_BYTES_PER_PIXEL = 2; // RGB565
#endif
    constexpr uint32_t LVGL_BUFFER_LINES = 40;

    // Derived
    constexpr size_t LCD_TOTAL_PIXELS = (LCD_H_RES * LCD_V_RES);
    constexpr size_t LCD_FRAME_BUFFER_SIZE = (LCD_TOTAL_PIXELS * LCD_BYTES_PER_PIXEL);
    constexpr size_t LVGL_BUFFER_SIZE = (LCD_H_RES * LVGL_BUFFER_LINES * LCD_BYTES_PER_PIXEL);
}

// Where the LVGL draw buffers are allocated.
enum class lvgl_buffer_memory : uint8_t {
    INTERNAL = 0,
    PSRAM,
};

// LVGL rendering mode.
enum class lvgl_render_mode : uint8_t {
    PARTIAL = 0,
    FULL,
};

// Parameterized buffer/display creation (internal, used by display_port).
lv_display_t *lvgl_init_double_runtime(uint16_t h_res, uint16_t v_res,
                                       uint16_t buffer_lines, uint8_t buffer_count,
                                       lvgl_buffer_memory memory, lvgl_render_mode render_mode);

lv_display_t *lvgl_init_triple_runtime(uint16_t h_res, uint16_t v_res,
                                       uint16_t buffer_lines, uint8_t buffer_count,
                                       lvgl_buffer_memory memory, lvgl_render_mode render_mode);


// ---------------------
// DOUBLE BUFFERING
// ---------------------

/**
 * @brief Partial Double Buffering with Internal RAM
 */
lv_display_t *lvgl_init_double_internal_partial(void);

/**
 * @brief Full Double Buffering with Internal RAM
 */
lv_display_t *lvgl_init_double_internal_full(void);

/**
 * @brief Partial Double Buffering with External PSRAM
 */
lv_display_t *lvgl_init_double_psram_partial(void);

/**
 * @brief Full Double Buffering with External PSRAM
 */
lv_display_t *lvgl_init_double_psram_full(void);

// ---------------------
// TRIPLE BUFFERING
// ---------------------

/**
 * @brief Partial Triple Buffering with Internal RAM
 */
lv_display_t *lvgl_init_triple_internal_partial(void);

/**
 * @brief Full Triple Buffering with Internal RAM
 */
lv_display_t *lvgl_init_triple_internal_full(void);

/**
 * @brief Partial Triple Buffering with External PSRAM
 */
lv_display_t *lvgl_init_triple_psram_partial(void);

/**
 * @brief Full Triple Buffering with External PSRAM
 */
lv_display_t *lvgl_init_triple_psram_full(void);

#endif /* LVGL_BUFFER_INIT_HPP_ */
