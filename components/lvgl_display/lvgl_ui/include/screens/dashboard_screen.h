#ifndef LVGL_UI_DASHBOARD_SCREEN_H
#define LVGL_UI_DASHBOARD_SCREEN_H

#include "lvgl.h"
#include "lvgl_ui_types.h"
#include "device_data.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *dashboard_screen_create(lv_obj_t *parent);
void dashboard_screen_set_status(const lvgl_master_status_t *status);
void dashboard_screen_set_battery(const lvgl_master_battery_data_t *data);
void dashboard_screen_set_system_monitor(const device_data_snapshot_t *snapshot);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_DASHBOARD_SCREEN_H */
