#ifndef LVGL_UI_TERMINAL_SCREEN_H
#define LVGL_UI_TERMINAL_SCREEN_H

#include "lvgl.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *terminal_screen_create(lv_obj_t *parent);
void terminal_screen_set_active(bool active);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_TERMINAL_SCREEN_H */
