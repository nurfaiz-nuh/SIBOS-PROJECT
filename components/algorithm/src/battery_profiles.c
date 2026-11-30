#include "battery_profiles.h"

/*
 * Lishen manufacturer listing:
 * https://en.lishen.com.cn/content/details_617_2355.html
 *
 * Published ratings: 2.50 Ah at 0.2C, 3.60 V standard voltage,
 * 2.5-4.2 V voltage range, 4.0 A maximum charge current,
 * and 30 A maximum discharge current.
 *
 * The manufacturer page does not publish a cell-specific OCV/SOC table.
 * Keep OCV correction disabled until an official characterization table or
 * validated measurement curve is available.
 */
static const battery_cell_profile_t s_lishen_lr1865ld = {
    .model = "Lishen LR1865LD",
    .nominal_capacity_ah = 2.50f,
    .nominal_voltage_v = 3.60f,
    .minimum_voltage_v = 2.50f,
    .maximum_voltage_v = 4.20f,
    .maximum_charge_current_a = 4.00f,
    .maximum_discharge_current_a = 30.0f,
    .estimator = {
        .capacity_ah = 2.50f,
        .ocv_curve = NULL,
        .ocv_curve_count = 0U,
        .rest_current_threshold_a = 0.05f,
        .ocv_correction_gain = 0.0f,
        .max_integration_interval_s = 5U,
    },
};

const battery_cell_profile_t *battery_profile_lishen_lr1865ld(void)
{
    return &s_lishen_lr1865ld;
}
