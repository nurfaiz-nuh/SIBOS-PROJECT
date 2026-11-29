#ifndef LVGL_UI_STATUS_BAR_H
#define LVGL_UI_STATUS_BAR_H

#include "lvgl.h"
#include "lvgl_ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

void status_bar_create(lv_obj_t *parent);
void status_bar_update(const lvgl_master_status_t *status);
void status_bar_set_theme(bool dark);
void status_bar_set_wifi_state(bool connected, bool connecting);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_STATUS_BAR_H */
