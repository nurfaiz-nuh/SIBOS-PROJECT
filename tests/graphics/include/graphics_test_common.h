#pragma once

#include "lvgl.h"

/* Shared high-contrast text colors for the dark graphics-test screens. */
#define GRAPHICS_TEST_COLOR_TEXT      0xF3F8FC
#define GRAPHICS_TEST_COLOR_SECONDARY 0xC5D0DD

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *graphics_test_create_screen(lv_display_t *display, const char *title);
void graphics_test_add_back_button(lv_obj_t *screen);

#ifdef __cplusplus
}
#endif
