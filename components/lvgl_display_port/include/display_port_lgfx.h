#ifndef DISPLAY_PORT_LGFX_H
#define DISPLAY_PORT_LGFX_H

#include "display_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the LovyanGFX (ILI9341 + XPT2046) backend.
 *
 * The panel and touch hardware are configured in lgfx_config.hpp/.cpp.
 * LVGL's built-in LovyanGFX driver provides the flush and touch callbacks.
 *
 * @param config Display configuration.
 * @return LVGL display handle, or NULL on failure.
 */
lv_display_t *display_port_lgfx_init(const display_port_config_t *config);

#ifdef __cplusplus
}
#endif

#endif /* DISPLAY_PORT_LGFX_H */
