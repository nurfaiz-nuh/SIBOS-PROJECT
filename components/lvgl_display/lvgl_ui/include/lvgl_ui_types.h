#ifndef LVGL_UI_TYPES_H
#define LVGL_UI_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

/* LVGL 9.4 has the charge/lightning glyph but no FLASH alias. */
#ifndef LV_SYMBOL_FLASH
#define LV_SYMBOL_FLASH LV_SYMBOL_CHARGE
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LVGL_MASTER_PAGE_HOME = 0,
    LVGL_MASTER_PAGE_WEATHER,
    LVGL_MASTER_PAGE_CHARGING,
    LVGL_MASTER_PAGE_MAIN_BATTERY,
    LVGL_MASTER_PAGE_DISCHARGING,
    LVGL_MASTER_PAGE_MCU_BATTERY,
    LVGL_MASTER_PAGE_FILE_LISTS,
    LVGL_MASTER_PAGE_LOGGED_USERS,
    LVGL_MASTER_PAGE_FIRMWARE,
    LVGL_MASTER_PAGE_TERMINAL,
    LVGL_MASTER_PAGE_COUNT
} lvgl_master_page_t;

typedef enum {
    LVGL_MASTER_LOGIN_PENDING = 0,
    LVGL_MASTER_LOGIN_SUCCEEDED,
    LVGL_MASTER_LOGIN_FAILED
} lvgl_master_login_state_t;

typedef enum {
    LVGL_BATTERY_MAIN = 0,
    LVGL_BATTERY_MCU
} lvgl_battery_id_t;

/* Optional device values. NULL strings and invalid measurements are displayed as placeholders. */
typedef struct {
    const char *username;
    const char *wifi_ssid;
    const char *date_text;
    const char *time_text;
    const char *system_state;
    bool wifi_connected;
    bool temperature_valid;
    float temperature_c;

    /*
     * Set true when the device is operating as a Wi-Fi access point.
     * When false, wifi_connected indicates STA connectivity.
     */
    bool wifi_ap_mode;
} lvgl_master_status_t;

/* history/forecast arrays are copied into the chart during the update call. */
typedef struct {
    float voltage_v;
    float current_a;
    float power_w;
    float energy_wh;
    float state_of_charge_percent;
    bool valid;
    const float *history_values;
    size_t history_count;
} lvgl_master_battery_data_t;

/* power_history_w is copied into the chart during the update call. */
typedef struct {
    float voltage_v;
    float current_a;
    float power_w;
    float energy_wh;
    float frequency_hz;
    float power_factor;
    bool valid;
    const float *power_history_w;
    size_t history_count;
} lvgl_master_power_data_t;

typedef struct {
    const char *name;
    bool is_directory;
    uint64_t size_bytes;
} lvgl_master_file_entry_t;

typedef struct {
    const char *username;
    const char *role;
    const char *since_text;
    const char *ip_address;
    const char *browser;
    uint32_t last_seen_seconds;
    uint32_t request_count;
    uint32_t session_id;
    uint32_t visitor_id;
    bool administrator;
    bool authenticated;
    bool active;
} lvgl_master_user_entry_t;

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_TYPES_H */
