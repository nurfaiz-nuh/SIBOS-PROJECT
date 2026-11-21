#ifndef DISPLAY_PORT_QEMU_H
#define DISPLAY_PORT_QEMU_H

#include "display_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the QEMU virtual RGB panel backend.
 *
 * Only rotation 0 is supported by the QEMU panel.
 *
 * @param config Display configuration.
 * @return LVGL display handle, or NULL on failure.
 */
lv_display_t *display_port_qemu_init(const display_port_config_t *config);

#ifdef __cplusplus
}
#endif

#endif /* DISPLAY_PORT_QEMU_H */
