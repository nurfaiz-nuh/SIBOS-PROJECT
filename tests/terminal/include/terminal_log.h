#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TERMINAL_LOG_ENTRY_TEXT_MAX 192U
#define TERMINAL_LOG_ENTRY_CAPACITY 80U

typedef struct {
    uint32_t sequence;
    uint32_t timestamp_ms;
    char level;
    char text[TERMINAL_LOG_ENTRY_TEXT_MAX];
} terminal_log_entry_t;

/* Install a RAM-only ESP_LOG capture hook while preserving the existing UART
 * output handler. Safe to call more than once. */
esp_err_t terminal_log_capture_init(void);

/* Identifies this firmware boot so connected browsers can reset old cursors. */
uint32_t terminal_log_boot_id(void);

/* Copy log entries newer than after_sequence. If entries were overwritten,
 * dropped is set and the earliest retained entries are returned. */
esp_err_t terminal_log_read_since(uint32_t after_sequence,
                                  terminal_log_entry_t *entries,
                                  size_t capacity,
                                  size_t *count,
                                  uint32_t *latest_sequence,
                                  bool *dropped);

#ifdef __cplusplus
}
#endif
