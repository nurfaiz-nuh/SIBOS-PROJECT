#pragma once

#include "battery_estimator.h"

/* Customer-supplied main battery pack rating; this does not imply an SOC. */
#define BATTERY_MAIN_PACK_CHEMISTRY       "24V LiFePO4"
#define BATTERY_MAIN_PACK_CAPACITY_AH     80.0f
#define BATTERY_MAIN_PACK_CAPACITY_MAH    80000UL

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Datasheet-backed single-cell profile for the Lishen LR1865LD.
 *
 * This is a one-cell profile, not a 24 V pack profile. The profile carries
 * nominal ratings for display/configuration and a coulomb-counting estimator
 * capacity. No OCV/SOC table is supplied because the public manufacturer
 * product page does not publish a characterized OCV curve.
 *
 * The estimator must be seeded with a trusted SOC before it can produce a
 * percentage. Verify INA226 shunt calibration and current polarity first.
 */
typedef struct {
    const char *model;
    float nominal_capacity_ah;
    float nominal_voltage_v;
    float minimum_voltage_v;
    float maximum_voltage_v;
    float maximum_charge_current_a;
    float maximum_discharge_current_a;
    battery_estimator_config_t estimator;
} battery_cell_profile_t;

/** Return the built-in Lishen LR1865LD profile. */
const battery_cell_profile_t *battery_profile_lishen_lr1865ld(void);

#ifdef __cplusplus
}
#endif
