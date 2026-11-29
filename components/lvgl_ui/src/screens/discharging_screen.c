#include "screens/discharging_screen.h"
#include "widgets/ui_components.h"

static ui_metric_card_t s_voltage;
static ui_metric_card_t s_current;
static ui_metric_card_t s_power;
static ui_metric_card_t s_frequency;
static ui_metric_card_t s_power_factor;
static ui_metric_card_t s_energy;
static ui_trend_chart_t s_chart;
static bool s_created;

lv_obj_t *discharging_screen_create(lv_obj_t *parent)
{
    lv_obj_t *page = ui_page_create(parent);
    if (page == NULL) {
        return NULL;
    }

    ui_page_add_header(page, "Discharging", "Output electrical characteristics and load", UI_DEVICE_SOURCE_PZEM004T);

    lv_obj_t *metrics = lv_obj_create(page);
    lv_obj_set_size(metrics, lv_pct(100), 190);
    lv_obj_set_style_bg_opa(metrics, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(metrics, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(metrics, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(metrics, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_column(metrics, 6, LV_PART_MAIN);
    lv_obj_set_flex_flow(metrics, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(metrics, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(metrics, false);

    ui_metric_card_create(metrics, "VOLTAGE", "V", &s_voltage);
    ui_metric_card_create(metrics, "CURRENT", "A", &s_current);
    ui_metric_card_create(metrics, "POWER", "W", &s_power);
    ui_metric_card_create(metrics, "FREQUENCY", "Hz", &s_frequency);
    ui_metric_card_create(metrics, "POWER FACTOR", "PF", &s_power_factor);
    ui_metric_card_create(metrics, "ENERGY", "Wh", &s_energy);

    ui_trend_chart_create(page, "Discharging power",
                          "Power delivered (W)", false, &s_chart);
    s_created = true;
    return page;
}

void discharging_screen_set_data(const lvgl_master_power_data_t *data)
{
    if (!s_created) {
        return;
    }

    bool valid = data != NULL && data->valid;
    ui_metric_card_set_value(&s_voltage, valid, data != NULL ? data->voltage_v : 0.0f, 2);
    ui_metric_card_set_value(&s_current, valid, data != NULL ? data->current_a : 0.0f, 2);
    ui_metric_card_set_value(&s_power, valid, data != NULL ? data->power_w : 0.0f, 1);
    ui_metric_card_set_value(&s_frequency, valid, data != NULL ? data->frequency_hz : 0.0f, 1);
    ui_metric_card_set_value(&s_power_factor, valid, data != NULL ? data->power_factor : 0.0f, 2);
    ui_metric_card_set_energy(&s_energy, valid, data != NULL ? data->energy_wh : 0.0f);

    ui_trend_chart_set_data(&s_chart,
                            valid && data != NULL ? data->power_history_w : NULL,
                            valid && data != NULL ? data->history_count : 0U,
                            NULL, 0U);
}
