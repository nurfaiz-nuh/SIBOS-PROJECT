#ifndef QEMU_MOUSE_INPUT_HPP
#define QEMU_MOUSE_INPUT_HPP

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Register an LVGL pointer device fed by host mouse events over QEMU
 *        UART1 (the second QEMU serial backend).
 *
 * Host-side sender: tools/qemu_mouse_bridge.py
 * Wire frame: A5 5A x_lo x_hi y_lo y_hi buttons xor_checksum
 * buttons bit 0 is the left mouse button.
 */
bool qemu_mouse_input_init(lv_display_t *display, uint16_t h_res, uint16_t v_res);

#ifdef __cplusplus
}
#endif

#endif /* QEMU_MOUSE_INPUT_HPP */
