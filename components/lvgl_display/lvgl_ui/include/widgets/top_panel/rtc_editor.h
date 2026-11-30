#ifndef TOP_PANEL_RTC_EDITOR_H
#define TOP_PANEL_RTC_EDITOR_H

#include <time.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*rtc_editor_back_cb_t)(void *user_data);
typedef void (*rtc_editor_network_time_cb_t)(void *user_data);
typedef void (*rtc_editor_time_format_cb_t)(void *user_data);

/** Set the callback used by the DATE & TIME page's network-time button. */
void rtc_editor_set_network_time_callback(
    rtc_editor_network_time_cb_t callback,
    void *user_data);
/** Set the callback used when the global 12/24-hour preference changes. */
void rtc_editor_set_time_format_callback(
    rtc_editor_time_format_cb_t callback,
    void *user_data);

/** Create the RTC overview page as a hidden child of parent. */
lv_obj_t *rtc_editor_create(lv_obj_t *parent,
                            rtc_editor_back_cb_t back_cb,
                            void *user_data);

/** Refresh the overview from the Core-0 device-monitor snapshot. */
void rtc_editor_refresh(void);

/** Close the dedicated date/time modal if it is open. */
void rtc_editor_close_window(void);

/** Read the current DS3231 date/time from the shared snapshot. */
esp_err_t rtc_editor_get_current_time(struct tm *out);

#ifdef __cplusplus
}
#endif

#endif /* TOP_PANEL_RTC_EDITOR_H */
