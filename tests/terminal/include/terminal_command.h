#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TERMINAL_COMMAND_WEB_MAX_LENGTH 128U
#define TERMINAL_COMMAND_WEB_OUTPUT_MAX 2048U

/* Starts the USB Serial/JTAG console and the isolated browser command worker. */
esp_err_t terminal_command_start(void);

/* Queue one allow-listed device command for execution outside HTTPD context. */
esp_err_t terminal_command_submit_web(const char *command,
                                      uint32_t *request_id);

/* Read a completed browser command. A completed result is consumed by this call. */
esp_err_t terminal_command_get_web_result(uint32_t request_id,
                                          char *output,
                                          size_t output_size,
                                          bool *done,
                                          bool *truncated);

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
