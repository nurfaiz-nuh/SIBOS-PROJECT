#ifndef LVGL_BUFFER_H
#define LVGL_BUFFER_H

#include <stdint.h>

#include "display_port.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Owned set of LVGL draw buffers.
 *
 * The draw buffer descriptors must stay alive for as long as the display uses
 * them, therefore they live inside this heap-allocated structure.
 */
typedef struct {
    void *buf[3];
    lv_draw_buf_t draw_buf[3];
    uint32_t size;
    uint32_t stride;
    uint32_t height;
    uint8_t count;
    lv_color_format_t color_format;
    lv_display_render_mode_t render_mode;
} lvgl_buffer_set_t;

typedef struct {
    uint16_t h_res;
    uint16_t v_res;
    uint16_t lines;
    uint8_t count;
    lv_color_format_t color_format;
    display_port_buffer_memory_t memory;
    display_port_render_mode_t render_mode;
} lvgl_buffer_config_t;

/**
 * @brief Allocate one, two or three draw buffers.
 *
 * @param config Buffer configuration.
 * @return Buffer set, or NULL on failure.
 */
lvgl_buffer_set_t *lvgl_buffer_set_create(const lvgl_buffer_config_t *config);

/**
 * @brief Install the buffer set on a display.
 *
 * Uses the raw-buffer API for one/two buffers and the draw-buffer API for
 * three buffers (triple buffering).
 *
 * @param disp  LVGL display.
 * @param set   Buffer set created by lvgl_buffer_set_create().
 */
void lvgl_buffer_set_apply(lv_display_t *disp, lvgl_buffer_set_t *set);

/**
 * @brief Release a buffer set.
 *
 * The display must not use the buffers anymore.
 *
 * @param set Buffer set, may be NULL.
 */
void lvgl_buffer_set_free(lvgl_buffer_set_t *set);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_BUFFER_H */
