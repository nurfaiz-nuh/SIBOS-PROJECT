#ifndef LVGL_UI_STATUS_BAR_H
#define LVGL_UI_STATUS_BAR_H

#include "lvgl.h"
#include "lvgl_ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

void status_bar_create(lv_obj_t *parent);
lv_obj_t *status_bar_get_root(void);
lv_obj_t *status_bar_get_pull_tab(void);
void status_bar_update(const lvgl_master_status_t *status);
void status_bar_set_theme(bool dark);
void status_bar_set_wifi_state(bool connected, bool connecting);
void status_bar_set_wifi_mode(bool connected, bool connecting, bool ap_active);
void status_bar_set_datetime(const char *time_text, const char *date_text);
void status_bar_clear_datetime_override(void);
void status_bar_set_temperature(bool valid, float temperature_c);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_STATUS_BAR_H */
