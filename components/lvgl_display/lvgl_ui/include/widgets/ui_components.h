#ifndef LVGL_UI_COMPONENTS_H
#define LVGL_UI_COMPONENTS_H

#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UI_COLOR_BACKGROUND  0x0B1220  // #0B1220
#define UI_COLOR_PANEL       0x142033  // #142033
#define UI_COLOR_CARD        0x192A40  // #192A40
#define UI_COLOR_BORDER      0x2B3E56  // #2B3E56
#define UI_COLOR_TEXT        0xF3F8FC  // #F3F8FC
#define UI_COLOR_MUTED       0x91A5BC  // #91A5BC
#define UI_COLOR_ACCENT      0x38BDF8  // #38BDF8
#define UI_COLOR_GREEN       0x34D399  // #34D399
#define UI_COLOR_ORANGE      0xFBBF24  // #FBBF24
#define UI_COLOR_RED         0xFB7185  // #FB7185
#define UI_COLOR_GRID        0x31445C  // #31445C

typedef struct {
    lv_obj_t *root;
    lv_obj_t *value_label;
    lv_obj_t *unit_label;
} ui_metric_card_t;

#define UI_CHART_POINT_COUNT 12U

typedef struct {
    lv_obj_t *root;
    lv_obj_t *chart;
    lv_obj_t *empty_label;
    lv_chart_series_t *history;
    lv_chart_series_t *forecast;
    bool has_forecast;
    bool data_initialized;
    uint8_t history_count_cache;
    uint8_t forecast_count_cache;
    int32_t history_cache[UI_CHART_POINT_COUNT];
    int32_t forecast_cache[UI_CHART_POINT_COUNT];
    int32_t axis_range_max_cache;
} ui_trend_chart_t;

typedef enum {
    UI_DEVICE_SOURCE_NONE = 0,
    UI_DEVICE_SOURCE_DS3231,
    UI_DEVICE_SOURCE_PZEM017,
    UI_DEVICE_SOURCE_PZEM004T,
    UI_DEVICE_SOURCE_INA226,
    UI_DEVICE_SOURCE_SD_CARD,
    UI_DEVICE_SOURCE_LITTLEFS,
    UI_DEVICE_SOURCE_NVS_FLASH,
    UI_DEVICE_SOURCE_COUNT
} ui_device_source_t;

typedef enum {
    UI_DEVICE_STATUS_RED = 0,   /* No response / unavailable */
    UI_DEVICE_STATUS_BLUE,      /* Communication available; measurement data unavailable */
    UI_DEVICE_STATUS_GREEN,     /* Valid measurement data available */
    UI_DEVICE_STATUS_MUTED      /* No device binding / status not applicable */
} ui_device_status_t;

/* Standard action buttons cancel when the pointer/finger slides outside.
 * The pull-action button intentionally keeps its press for drawer gestures. */
lv_obj_t *ui_button_create_cancelable(lv_obj_t *parent);

/* Apply semantic success/danger colors without changing native LVGL geometry. */
void ui_button_set_semantic_color(lv_obj_t *button, uint32_t color);
lv_obj_t *ui_pull_action_button_create(lv_obj_t *parent);

lv_obj_t *ui_page_create(lv_obj_t *parent);
lv_obj_t *ui_page_add_header(lv_obj_t *page, const char *title, const char *subtitle,
                             ui_device_source_t source);
void ui_page_set_header_status_dot(lv_obj_t *dot, ui_device_status_t status);
void ui_page_set_device_status(ui_device_source_t source, ui_device_status_t status);

void ui_metric_card_create(lv_obj_t *parent,
                           const char *title,
                           const char *unit,
                           ui_metric_card_t *card);
void ui_metric_card_set_value(ui_metric_card_t *card,
                              bool valid,
                              float value,
                              unsigned decimals);
void ui_metric_card_set_energy(ui_metric_card_t *card, bool valid, float energy_wh);

void ui_trend_chart_create(lv_obj_t *parent,
                           const char *title,
                           const char *subtitle,
                           bool with_forecast,
                           ui_trend_chart_t *chart);
void ui_trend_chart_set_data(ui_trend_chart_t *chart,
                             const float *history,
                             size_t history_count,
                             const float *forecast,
                             size_t forecast_count);
void ui_components_refresh_theme(void);

typedef enum {
    UI_BATTERY_ICON_EMPTY = 0,
    UI_BATTERY_ICON_1,
    UI_BATTERY_ICON_2,
    UI_BATTERY_ICON_3,
    UI_BATTERY_ICON_4,
    UI_BATTERY_ICON_5,
    UI_BATTERY_ICON_FULL
} ui_battery_icon_level_t;

lv_obj_t *ui_custom_battery_icon_create(lv_obj_t *parent);
void ui_custom_battery_icon_set_level(lv_obj_t *icon,
                                      ui_battery_icon_level_t level);
void ui_custom_battery_icon_set_percent(lv_obj_t *icon,
                                        bool valid,
                                        float state_of_charge_percent);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_COMPONENTS_H */
