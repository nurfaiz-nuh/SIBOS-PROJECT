#pragma once

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Create the graphics-test launcher on the supplied LVGL display.
 * The caller must already have called lv_init() and created the display.
 */
esp_err_t graphics_tests_start(lv_display_t *display);

/* Return from an individual test screen to the launcher. */
void graphics_tests_show_menu(void);

/* Return the display used by the launcher, or NULL before start. */
lv_display_t *graphics_tests_get_display(void);

#ifdef __cplusplus
}
#endif
