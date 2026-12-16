#pragma once

#include "lvgl.h"
#include "telemetry_weather.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *weather_screen_create(lv_obj_t *parent);
void weather_screen_prepare_chart_view(void);
void weather_screen_set_status(const telemetry_weather_snapshot_t *snapshot);
void weather_screen_set_data(const telemetry_weather_snapshot_t *snapshot);

#ifdef __cplusplus
}
#endif
