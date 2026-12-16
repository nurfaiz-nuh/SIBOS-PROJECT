#ifndef LVGL_MASTER_H
#define LVGL_MASTER_H

#include "lvgl.h"
#include "lvgl_ui_types.h"
#include "telemetry_history.h"
#include "device_data.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Build the persistent UI shell and open the Home dashboard.
 *
 * Call once after lv_init() and display_port_init().
 */
void lvgl_master_create(void);

/** Navigate between persistent UI pages without recreating the shell. */
void lvgl_master_show_page(lvgl_master_page_t page);

/** Read the currently selected page. */
lvgl_master_page_t lvgl_master_get_active_page(void);

/** Update the persistent status bar and Home welcome panel. */
void lvgl_master_set_status(const lvgl_master_status_t *status);

/** Update page indicators from the latest shared hardware snapshot. */
void lvgl_master_set_device_snapshot(const device_data_snapshot_t *snapshot);

/** Update either battery page. */
void lvgl_master_set_battery_data(lvgl_battery_id_t battery, const lvgl_master_battery_data_t *data);

/** Update the Charging page. */
void lvgl_master_set_charging_data(const lvgl_master_power_data_t *data);

/** Update the Discharging page. */
void lvgl_master_set_discharging_data(const lvgl_master_power_data_t *data);

/* Select how missing persisted telemetry samples are rendered in LVGL graphs.
 * Default: TELEMETRY_HISTORY_MISSING_UNAVAILABLE (line gaps). */
void lvgl_master_set_telemetry_history_missing_policy(
    telemetry_history_missing_policy_t policy);

/** Replace the visible file-manager entries. */
void lvgl_master_set_file_entries(const lvgl_master_file_entry_t *entries, size_t count);

/** Update the protected Owner account status shown on Web Clients. */
void lvgl_master_set_web_auth_status(bool available, bool configured);

/** Replace the visible logged-in user list. */
void lvgl_master_set_logged_users(const lvgl_master_user_entry_t *users, size_t count);

/** Show a short, non-modal web-login notification above the current page. */
void lvgl_master_show_login_notification(const char *username,
                                         lvgl_master_login_state_t state,
                                         const char *role);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_MASTER_H */
