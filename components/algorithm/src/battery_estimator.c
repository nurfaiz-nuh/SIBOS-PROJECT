#include "battery_estimator.h"

#include <math.h>
#include <string.h>

static float clamp_soc(float value)
{
    if (value < 0.0f) return 0.0f;
    if (value > 100.0f) return 100.0f;
    return value;
}

esp_err_t battery_estimator_validate(const battery_estimator_config_t *config)
{
    if (config == NULL || !isfinite(config->capacity_ah) ||
        config->capacity_ah < 0.0f ||
        !isfinite(config->rest_current_threshold_a) ||
        config->rest_current_threshold_a < 0.0f ||
        !isfinite(config->ocv_correction_gain) ||
        config->ocv_correction_gain < 0.0f ||
        config->ocv_correction_gain > 1.0f ||
        config->max_integration_interval_s == 0U) {
        return ESP_ERR_INVALID_ARG;
    }

    if ((config->ocv_curve == NULL && config->ocv_curve_count != 0U) ||
        (config->ocv_curve != NULL && config->ocv_curve_count < 2U)) {
        return ESP_ERR_INVALID_ARG;
    }

    for (size_t i = 0; i < config->ocv_curve_count; ++i) {
        const battery_ocv_point_t *point = &config->ocv_curve[i];
        if (!isfinite(point->voltage_v) ||
            !isfinite(point->state_of_charge_percent) ||
            point->state_of_charge_percent < 0.0f ||
            point->state_of_charge_percent > 100.0f) {
            return ESP_ERR_INVALID_ARG;
        }
        if (i > 0U) {
            const battery_ocv_point_t *previous = &config->ocv_curve[i - 1U];
            if (point->voltage_v <= previous->voltage_v ||
                point->state_of_charge_percent <
                    previous->state_of_charge_percent) {
                return ESP_ERR_INVALID_ARG;
            }
        }
    }
    return ESP_OK;
}

void battery_estimator_reset(battery_estimator_state_t *state)
{
    if (state != NULL) memset(state, 0, sizeof(*state));
}

esp_err_t battery_estimator_set_soc(battery_estimator_state_t *state,
                                    float soc_percent, int64_t sampled_at_us)
{
    if (state == NULL || !isfinite(soc_percent) ||
        soc_percent < 0.0f || soc_percent > 100.0f ||
        sampled_at_us <= 0) {
        return ESP_ERR_INVALID_ARG;
    }
    state->valid = true;
    state->state_of_charge_percent = soc_percent;
    state->source = BATTERY_ESTIMATE_SEEDED;
    state->last_current_sample_us = sampled_at_us;
    return ESP_OK;
}

static bool estimate_ocv_soc(const battery_estimator_config_t *config,
                             float voltage_v, float *soc_out)
{
    if (config->ocv_curve == NULL || config->ocv_curve_count < 2U ||
        soc_out == NULL || !isfinite(voltage_v)) return false;

    const battery_ocv_point_t *curve = config->ocv_curve;
    const size_t count = config->ocv_curve_count;
    if (voltage_v <= curve[0].voltage_v) {
        *soc_out = curve[0].state_of_charge_percent;
        return true;
    }
    if (voltage_v >= curve[count - 1U].voltage_v) {
        *soc_out = curve[count - 1U].state_of_charge_percent;
        return true;
    }

    for (size_t i = 1U; i < count; ++i) {
        if (voltage_v <= curve[i].voltage_v) {
            const battery_ocv_point_t *low = &curve[i - 1U];
            const battery_ocv_point_t *high = &curve[i];
            const float fraction =
                (voltage_v - low->voltage_v) /
                (high->voltage_v - low->voltage_v);
            *soc_out = low->state_of_charge_percent +
                       fraction * (high->state_of_charge_percent -
                                   low->state_of_charge_percent);
            return true;
        }
    }
    return false;
}

esp_err_t battery_estimator_update(battery_estimator_state_t *state,
                                   const battery_estimator_config_t *config,
                                   const battery_measurement_t *measurement)
{
    if (state == NULL || measurement == NULL) return ESP_ERR_INVALID_ARG;
    const esp_err_t config_error = battery_estimator_validate(config);
    if (config_error != ESP_OK) return config_error;
    if (measurement->sampled_at_us <= 0 ||
        (measurement->voltage_valid && !isfinite(measurement->voltage_v)) ||
        (measurement->current_valid && !isfinite(measurement->current_a))) {
        return ESP_ERR_INVALID_ARG;
    }

    if (measurement->current_valid) {
        if (state->valid && state->last_current_sample_us > 0 &&
            measurement->sampled_at_us > state->last_current_sample_us &&
            config->capacity_ah > 0.0f) {
            const int64_t elapsed_us =
                measurement->sampled_at_us - state->last_current_sample_us;
            const uint64_t max_interval_us =
                (uint64_t)config->max_integration_interval_s * 1000000ULL;
            if ((uint64_t)elapsed_us <= max_interval_us) {
                const double elapsed_hours =
                    (double)elapsed_us / 3600000000.0;
                const double delta_soc =
                    (double)measurement->current_a * elapsed_hours /
                    (double)config->capacity_ah * 100.0;
                state->state_of_charge_percent =
                    clamp_soc(state->state_of_charge_percent -
                              (float)delta_soc);
                state->source = BATTERY_ESTIMATE_COULOMB_COUNT;
            }
        }
        state->last_current_sample_us = measurement->sampled_at_us;
    }

    const bool at_rest = measurement->current_valid &&
        fabsf(measurement->current_a) <= config->rest_current_threshold_a;
    if (measurement->voltage_valid && at_rest &&
        config->ocv_curve != NULL && config->ocv_correction_gain > 0.0f) {
        float ocv_soc = 0.0f;
        if (estimate_ocv_soc(config, measurement->voltage_v, &ocv_soc)) {
            if (!state->valid) {
                state->state_of_charge_percent = ocv_soc;
                state->valid = true;
                state->source = BATTERY_ESTIMATE_OCV;
            } else {
                const float error = ocv_soc - state->state_of_charge_percent;
                state->state_of_charge_percent =
                    clamp_soc(state->state_of_charge_percent +
                              error * config->ocv_correction_gain);
            }
        }
    }

    if (state->valid) {
        state->state_of_charge_percent =
            clamp_soc(state->state_of_charge_percent);
    } else {
        state->source = BATTERY_ESTIMATE_NONE;
    }
    return ESP_OK;
}
