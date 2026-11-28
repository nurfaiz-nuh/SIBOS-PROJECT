#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the USB Serial/JTAG command task on Core 0. */
esp_err_t terminal_command_start(void);

/*
 * Called by the Core 1 owner task. It services at most one pending request
 * per call. Sensor queue ownership remains with Core 1's normal UI loop.
 */
void terminal_command_core1_poll(bool display_ready,
                                 uint16_t display_width,
                                 uint16_t display_height);

#ifdef __cplusplus
}
#endif
