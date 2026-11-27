#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *graphics_test_create_screen(lv_display_t *display, const char *title);
void graphics_test_add_back_button(lv_obj_t *screen);

#ifdef __cplusplus
}
#endif
