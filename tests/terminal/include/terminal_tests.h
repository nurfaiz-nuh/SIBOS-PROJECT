#pragma once
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Start, poll or stop every terminal test selected in menuconfig.
 *
 * Each device also exposes its own *_test_start/poll/stop/is_started API
 * in its own header. Calls are safe from either core and may be issued from
 * different tasks at the same time; driver operations are serialized by the
 * shared terminal-test mutex.
 */
esp_err_t terminal_tests_start_enabled(void);
esp_err_t terminal_tests_poll_enabled(void);
esp_err_t terminal_tests_stop_enabled(void);
uint32_t terminal_tests_poll_interval_ms(void);

#ifdef __cplusplus
}
#endif
