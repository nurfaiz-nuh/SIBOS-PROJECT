#ifndef LVGL_UI_CHARGING_SCREEN_H
#define LVGL_UI_CHARGING_SCREEN_H

#include "lvgl.h"
#include "lvgl_ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *charging_screen_create(lv_obj_t *parent);
void charging_screen_set_data(const lvgl_master_power_data_t *data);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_CHARGING_SCREEN_H */
