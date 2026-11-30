#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float voltage_v;
    float state_of_charge_percent;
} battery_ocv_point_t;

typedef struct {
    /* Required for coulomb counting. Use 0 to disable that mode. */
    float capacity_ah;
    /* Optional chemistry/cell-specific OCV curve, ordered by rising voltage. */
    const battery_ocv_point_t *ocv_curve;
    size_t ocv_curve_count;
    /* OCV correction requires a valid current reading below this threshold. */
    float rest_current_threshold_a;
    /* 0 disables OCV correction; 1 fully corrects to the OCV estimate. */
    float ocv_correction_gain;
    /* Ignore a coulomb-counting interval longer than this many seconds. */
    uint32_t max_integration_interval_s;
} battery_estimator_config_t;

typedef enum {
    BATTERY_ESTIMATE_NONE = 0,
    BATTERY_ESTIMATE_SEEDED,
    BATTERY_ESTIMATE_OCV,
    BATTERY_ESTIMATE_COULOMB_COUNT
} battery_estimate_source_t;

typedef struct {
    bool voltage_valid;
    float voltage_v;
    bool current_valid;
    /* Positive current means discharge; negative current means charge. */
    float current_a;
    int64_t sampled_at_us;
} battery_measurement_t;

typedef struct {
    bool valid;
    float state_of_charge_percent;
    battery_estimate_source_t source;
    int64_t last_current_sample_us;
} battery_estimator_state_t;

/**
 * Validate capacity, correction settings and the chemistry-specific OCV
 * table. No default voltage-to-SOC curve is assumed.
 */
esp_err_t battery_estimator_validate(const battery_estimator_config_t *config);
void battery_estimator_reset(battery_estimator_state_t *state);
esp_err_t battery_estimator_set_soc(battery_estimator_state_t *state,
                                    float state_of_charge_percent,
                                    int64_t sampled_at_us);

/**
 * Integrate signed current against configured Ah capacity. OCV initialization
 * or correction is permitted only when a valid current reading confirms the
 * battery is within the configured rest-current threshold.
 */
esp_err_t battery_estimator_update(battery_estimator_state_t *state,
                                   const battery_estimator_config_t *config,
                                   const battery_measurement_t *measurement);

#ifdef __cplusplus
}
#endif
