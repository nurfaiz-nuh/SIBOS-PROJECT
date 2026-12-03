#ifndef CONTROL_MANAGER_H
#define CONTROL_MANAGER_H

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CONTROL_OUTPUT_SOURCE_BOOT = 0,
    CONTROL_OUTPUT_SOURCE_HARDWARE_SWITCH,
    CONTROL_OUTPUT_SOURCE_WEB,
} control_output_source_t;

typedef struct {
    bool output_on;
    bool switch_on;
    bool switch_valid;
    bool switch_boot_lockout;
    control_output_source_t output_source;
} control_manager_status_t;

/**
 * Initialize the shared board-output controller.
 *
 * BOARD_OPTO_AND_LED starts OFF and the active buzzer starts at the
 * inactive level selected by Kconfig. The switch input is normalized using
 * its configured active level. If the switch is already logically ON at
 * boot, it is ignored until it first moves OFF; the following OFF-to-ON
 * transition is accepted.
 *
 * Must be called once from a normal task before the web server starts.
 */
esp_err_t control_manager_init(void);

/**
 * Set the active-high board output.
 *
 * Both the HTTP server and the hardware-switch task use this same state
 * owner. The most recent accepted command controls the physical output.
 */
esp_err_t control_manager_set_output(bool enabled,
                                     control_output_source_t source);

/**
 * Request one diagnostic buzzer pulse without changing BOARD_OPTO_AND_LED.
 * Uses the configured active polarity and Kconfig beep duration.
 */
esp_err_t control_manager_test_buzzer(void);

/** Copy the latest output/switch state without blocking. */
esp_err_t control_manager_get_status(control_manager_status_t *status);

/** Human-readable source label: "boot", "hardware", or "web". */
const char *control_manager_source_name(control_output_source_t source);

#ifdef __cplusplus
}
#endif

#endif /* CONTROL_MANAGER_H */
