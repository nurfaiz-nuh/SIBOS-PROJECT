#ifndef DISPLAY_PORT_H
#define DISPLAY_PORT_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Where the LVGL draw buffers are allocated.
 */
typedef enum {
    DISPLAY_PORT_BUFFER_MEMORY_INTERNAL = 0,
    DISPLAY_PORT_BUFFER_MEMORY_PSRAM,
} display_port_buffer_memory_t;

/**
 * @brief LVGL rendering mode.
 */
typedef enum {
    DISPLAY_PORT_RENDER_MODE_PARTIAL = 0,
    DISPLAY_PORT_RENDER_MODE_FULL,
} display_port_render_mode_t;

/**
 * @brief Display port configuration.
 *
 * The panel dimensions are selected in Display port Kconfig and passed
 * here by core1_task.cpp. Graphics tests inspect the resulting LVGL display
 * for its live resolution.
 */
typedef struct {
    uint16_t h_res;                           /*!< Horizontal resolution in pixels */
    uint16_t v_res;                           /*!< Vertical resolution in pixels */
    uint16_t buffer_lines;                    /*!< Partial render mode buffer height */
    uint8_t buffer_count;                     /*!< Number of draw buffers: 1, 2 or 3 */
    uint8_t rotation;                         /*!< LVGL display rotation: 0, 1, 2 or 3 */
    bool enable_touch;                        /*!< Register the touch input device when supported */
    display_port_buffer_memory_t buffer_memory; /*!< Draw buffer memory type */
    display_port_render_mode_t render_mode;   /*!< LVGL render mode */
} display_port_config_t;

/**
 * @brief Initialize the display backend selected in Kconfig and register it
 *        with LVGL.
 *
 * lv_init() and lv_tick_set_cb() must have been called by the caller.
 *
 * @param config Display configuration.
 * @return LVGL display handle, or NULL on failure.
 */
lv_display_t *display_port_init(const display_port_config_t *config);

/**
 * @brief Put the physical/virtual panel into or out of its display-off state.
 *
 * The LVGL draw buffers remain allocated. The UI invalidates its root screen
 * after wake so the panel is repainted from the current widget tree.
 */
esp_err_t display_port_set_power_save(bool enabled);

/** Read one pixel from the physical LCD over SPI MISO; QEMU returns ESP_ERR_NOT_SUPPORTED. */
esp_err_t display_port_read_pixel_rgb(uint16_t x, uint16_t y, uint8_t *red, uint8_t *green, uint8_t *blue);

#ifdef __cplusplus
}
#endif

#endif /* DISPLAY_PORT_H */
