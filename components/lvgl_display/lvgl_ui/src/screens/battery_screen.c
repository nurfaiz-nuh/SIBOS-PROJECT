#include "screens/battery_screen.h"
#include "widgets/ui_components.h"

typedef struct {
    ui_metric_card_t voltage;
    ui_metric_card_t current;
    ui_metric_card_t power;
    ui_metric_card_t energy;
    ui_trend_chart_t chart;
    bool created;
} battery_screen_state_t;

static battery_screen_state_t s_battery_pages[2];

static bool valid_battery_id(lvgl_battery_id_t battery)
{
    return battery == LVGL_BATTERY_MAIN || battery == LVGL_BATTERY_MCU;
}

lv_obj_t *battery_screen_create(lv_obj_t *parent, lvgl_battery_id_t battery)
{
    if (!valid_battery_id(battery)) {
        return NULL;
    }

    battery_screen_state_t *state = &s_battery_pages[battery];
    lv_obj_t *page = ui_page_create(parent);
    if (page == NULL) {
        return NULL;
    }

    const bool is_main = battery == LVGL_BATTERY_MAIN;
    ui_page_add_header(page,
                       is_main ? "Main Battery" : "MCU Battery",
                       "Voltage, current, power and stored energy",
                       is_main ? UI_DEVICE_SOURCE_PZEM017 : UI_DEVICE_SOURCE_INA226);

    lv_obj_t *metrics = lv_obj_create(page);
    lv_obj_set_size(metrics, lv_pct(100), 127);
    lv_obj_set_style_bg_opa(metrics, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(metrics, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(metrics, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(metrics, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_column(metrics, 6, LV_PART_MAIN);
    lv_obj_set_flex_flow(metrics, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(metrics, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(metrics, false);

    ui_metric_card_create(metrics, "VOLTAGE", "V", &state->voltage);
    ui_metric_card_create(metrics, "CURRENT", "A", &state->current);
    ui_metric_card_create(metrics, "POWER", "W", &state->power);
    ui_metric_card_create(metrics, "ENERGY", "Wh", &state->energy);

    ui_trend_chart_create(page, "Battery prediction",
                          "State of charge (%)",
                          true, &state->chart);
    state->created = true;
    return page;
}

void battery_screen_set_data(lvgl_battery_id_t battery,
                              const lvgl_master_battery_data_t *data)
{
    if (!valid_battery_id(battery)) {
        return;
    }

    battery_screen_state_t *state = &s_battery_pages[battery];
    if (!state->created) {
        return;
    }

    bool valid = data != NULL && data->valid;
    ui_metric_card_set_value(&state->voltage, valid, data != NULL ? data->voltage_v : 0.0f, 2);
    ui_metric_card_set_value(&state->current, valid, data != NULL ? data->current_a : 0.0f, 2);
    ui_metric_card_set_value(&state->power, valid, data != NULL ? data->power_w : 0.0f, 1);
    ui_metric_card_set_energy(&state->energy, valid, data != NULL ? data->energy_wh : 0.0f);

    ui_trend_chart_set_data(&state->chart,
                            valid && data != NULL ? data->history_soc_percent : NULL,
                            valid && data != NULL ? data->history_count : 0U,
                            valid && data != NULL ? data->forecast_soc_percent : NULL,
                            valid && data != NULL ? data->forecast_count : 0U);
}
