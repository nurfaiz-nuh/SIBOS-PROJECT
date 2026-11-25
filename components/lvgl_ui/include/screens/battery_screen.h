#ifndef LVGL_UI_BATTERY_SCREEN_H
#define LVGL_UI_BATTERY_SCREEN_H

#include "lvgl.h"
#include "lvgl_ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *battery_screen_create(lv_obj_t *parent, lvgl_battery_id_t battery);
void battery_screen_set_data(lvgl_battery_id_t battery,
                              const lvgl_master_battery_data_t *data);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_BATTERY_SCREEN_H */
