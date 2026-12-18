#include "lvgl_master.h"
#include "widgets/ui_fonts.h"
#include "display_port.h"
#include "project_config.h"
#include "esp_log.h"
#if SIBOS_CFG_LVGL_DIAG_TIMER
#include "esp_timer.h"
#endif

#include "screens/dashboard_screen.h"
#include "screens/weather_screen.h"
#include "screens/battery_screen.h"
#include "screens/charging_screen.h"
#include "screens/discharging_screen.h"
#include "screens/file_manager_screen.h"
#include "screens/logged_users_screen.h"
#include "screens/firmware_screen.h"
#include "screens/terminal_screen.h"
#include "widgets/navigation_sidebar.h"
#include "widgets/top_panel.h"
#include "widgets/status_bar.h"
#include "widgets/top_panel/top_panel_config.h"
#include "widgets/ui_components.h"
#include "device_data.h"
#include "telemetry_history.h"
#include "storage_manager.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_language.h"

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#ifndef CONFIG_OPEN_METEO_WEATHER_ENABLE
#define CONFIG_OPEN_METEO_WEATHER_ENABLE 0
#endif

static const char *TAG = "lvgl_master";

#define SIDEBAR_COLLAPSED_WIDTH 38
#define MASTER_STATUS_BAR_HEIGHT 25

static lv_obj_t *s_root;
static lv_obj_t *s_page_area;
static lv_obj_t *s_pages[LVGL_MASTER_PAGE_COUNT];
static navigation_sidebar_t s_sidebar;
static lvgl_master_page_t s_active_page = LVGL_MASTER_PAGE_HOME;
static lv_obj_t *s_login_notification;
static lv_obj_t *s_login_notification_title;
static lv_obj_t *s_login_notification_user;
static lv_timer_t *s_login_notification_timer;

#define LOGIN_NOTIFICATION_PENDING_MS   5000U
#define LOGIN_NOTIFICATION_RESULT_MS     2400U
#define DISPLAY_POWER_IDLE_CHECK_MS       500U

static bool s_display_asleep;
static lv_timer_t *s_display_power_timer;


#if CONFIG_OPEN_METEO_WEATHER_ENABLE
static EXT_RAM_BSS_ATTR telemetry_weather_snapshot_t s_weather_snapshot;
static lv_timer_t *s_weather_timer;
static bool s_weather_ui_initialized;
static uint32_t s_weather_ui_data_revision;
static bool s_weather_ui_available;
static bool s_weather_ui_fetching;
static bool s_weather_ui_configured;
static bool s_weather_ui_cache_restored;
static uint64_t s_weather_ui_age_minute;
static char s_weather_ui_last_error[40];

static bool master_weather_ui_needs_update(
    const telemetry_weather_snapshot_t *snapshot)
{
    if (snapshot == NULL || !s_weather_ui_initialized) return true;
    return snapshot->data_revision != s_weather_ui_data_revision ||
           snapshot->available != s_weather_ui_available ||
           snapshot->fetching != s_weather_ui_fetching ||
           snapshot->configured != s_weather_ui_configured ||
           snapshot->cache_restored != s_weather_ui_cache_restored ||
           snapshot->updated_age_seconds / 60U != s_weather_ui_age_minute ||
           strcmp(snapshot->last_error, s_weather_ui_last_error) != 0;
}

static bool master_weather_ui_data_needs_update(
    const telemetry_weather_snapshot_t *snapshot)
{
    if (snapshot == NULL || !s_weather_ui_initialized) return true;
    return snapshot->data_revision != s_weather_ui_data_revision ||
           snapshot->available != s_weather_ui_available ||
           snapshot->configured != s_weather_ui_configured;
}

static void master_weather_ui_remember(
    const telemetry_weather_snapshot_t *snapshot)
{
    s_weather_ui_initialized = true;
    s_weather_ui_data_revision = snapshot->data_revision;
    s_weather_ui_available = snapshot->available;
    s_weather_ui_fetching = snapshot->fetching;
    s_weather_ui_configured = snapshot->configured;
    s_weather_ui_cache_restored = snapshot->cache_restored;
    s_weather_ui_age_minute = snapshot->updated_age_seconds / 60U;
    strlcpy(s_weather_ui_last_error, snapshot->last_error,
            sizeof(s_weather_ui_last_error));
}

static void master_weather_update_cb(lv_timer_t *timer)
{
    (void)timer;
#if SIBOS_CFG_LVGL_DIAG_TIMER
    const int64_t diag_start_us = esp_timer_get_time();
    int64_t diag_snapshot_us = 0;
    int64_t diag_weather_screen_us = 0;
#endif
    if (telemetry_weather_copy_snapshot(&s_weather_snapshot) != ESP_OK) return;
#if SIBOS_CFG_LVGL_DIAG_TIMER
    diag_snapshot_us = esp_timer_get_time() - diag_start_us;
#endif
    if (master_weather_ui_needs_update(&s_weather_snapshot) &&
        (!s_weather_ui_initialized ||
         s_active_page == LVGL_MASTER_PAGE_WEATHER)) {
#if SIBOS_CFG_LVGL_DIAG_TIMER
        const int64_t diag_weather_start_us = esp_timer_get_time();
#endif
        if (master_weather_ui_data_needs_update(&s_weather_snapshot)) {
            weather_screen_set_data(&s_weather_snapshot);
        } else {
            weather_screen_set_status(&s_weather_snapshot);
        }
        master_weather_ui_remember(&s_weather_snapshot);
#if SIBOS_CFG_LVGL_DIAG_TIMER
        diag_weather_screen_us = esp_timer_get_time() - diag_weather_start_us;
#endif
    }
#if SIBOS_CFG_LVGL_DIAG_TIMER
    const int64_t diag_sidebar_start_us = esp_timer_get_time();
#endif
    navigation_sidebar_set_weather(&s_sidebar, s_weather_snapshot.available,
                                   s_weather_snapshot.fetching,
                                   s_weather_snapshot.current.weather_code,
                                   s_weather_snapshot.current.is_day);
#if SIBOS_CFG_LVGL_DIAG_TIMER
    const int64_t diag_total_us = esp_timer_get_time() - diag_start_us;
    if (diag_total_us >= 10000) {
        ESP_LOGI(TAG,
                 "Weather UI update timing: total=%lld us snapshot=%lld us "
                 "weather_screen=%lld us sidebar=%lld us",
                 (long long)diag_total_us,
                 (long long)diag_snapshot_us,
                 (long long)diag_weather_screen_us,
                 (long long)(esp_timer_get_time() - diag_sidebar_start_us));
    }
#endif
}
#endif
static float s_main_voltage_history[UI_CHART_POINT_COUNT];
static float s_mcu_power_history[UI_CHART_POINT_COUNT];
static float s_discharging_power_history[UI_CHART_POINT_COUNT];
#if !SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE
static EXT_RAM_BSS_ATTR telemetry_history_snapshot_t s_history_snapshot;
#endif
static size_t s_history_count;
static telemetry_history_missing_policy_t s_history_missing_policy =
    TELEMETRY_HISTORY_MISSING_UNAVAILABLE;


static void master_refresh_telemetry_history(void)
{
#if SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE
    /* QEMU has no SD-backed sensor history; use demo waveforms. */
    static float demo_phase;
    s_history_count = UI_CHART_POINT_COUNT;
    for (size_t i = 0U; i < UI_CHART_POINT_COUNT; ++i) {
        const float angle = (float)i * 0.16f + demo_phase;
        s_main_voltage_history[i] = 25.6f + 1.05f * sinf(angle) + 0.22f * sinf(angle * 0.37f);
        s_mcu_power_history[i] = 1.35f + 0.42f * sinf(angle * 0.72f + 0.8f);
        s_discharging_power_history[i] = 82.0f + 31.0f * sinf(angle * 0.58f - 0.4f) + 7.0f * cosf(angle * 1.31f);
    }
    demo_phase += 0.075f;
    if (demo_phase >= 6.2831853f) demo_phase -= 6.2831853f;
    return;
#else
    const esp_err_t error = telemetry_history_copy_today(&s_history_snapshot);
    if (error == ESP_ERR_TIMEOUT) return;
    if (error != ESP_OK || !s_history_snapshot.file_available) {
        s_history_count = 0U;
        for (size_t i = 0U; i < UI_CHART_POINT_COUNT; ++i) {
            s_main_voltage_history[i] = NAN;
            s_mcu_power_history[i] = NAN;
            s_discharging_power_history[i] = NAN;
        }
        return;
    }

    s_history_count = s_history_snapshot.count > UI_CHART_POINT_COUNT
        ? UI_CHART_POINT_COUNT : s_history_snapshot.count;
    const size_t first = s_history_snapshot.count - s_history_count;
    for (size_t i = 0U; i < UI_CHART_POINT_COUNT; ++i) {
        s_main_voltage_history[i] = NAN;
        s_mcu_power_history[i] = NAN;
        s_discharging_power_history[i] = NAN;
    }
    for (size_t i = 0U; i < s_history_count; ++i) {
        const telemetry_history_point_t *point = &s_history_snapshot.points[first + i];
        s_main_voltage_history[i] = point->pzem017_voltage_valid
            ? point->pzem017_voltage_v
            : (s_history_missing_policy == TELEMETRY_HISTORY_MISSING_ZERO
                   ? 0.0f : NAN);
        s_mcu_power_history[i] = point->ina226_power_valid
            ? point->ina226_power_w
            : (s_history_missing_policy == TELEMETRY_HISTORY_MISSING_ZERO
                   ? 0.0f : NAN);
        s_discharging_power_history[i] = point->pzem004t_power_valid
            ? point->pzem004t_active_power_w
            : (s_history_missing_policy == TELEMETRY_HISTORY_MISSING_ZERO
                   ? 0.0f : NAN);
    }
#endif
}

static void master_display_set_asleep(bool asleep)
{
    if (s_display_asleep == asleep) {
        return;
    }

    const esp_err_t error = display_port_set_power_save(asleep);
    if (error != ESP_OK) {
        ESP_LOGW(TAG, "Could not %s display: %s",
                 asleep ? "sleep" : "wake", esp_err_to_name(error));
        return;
    }

    s_display_asleep = asleep;
    if (!asleep && s_root != NULL) {
        /* Repaint every layer from LVGL's retained widget tree after wake. */
        lv_obj_invalidate(s_root);
        lv_display_t *display = lv_display_get_default();
        if (display != NULL) {
            lv_obj_invalidate(lv_display_get_layer_top(display));
        }
    }

    ESP_LOGI(TAG, "Display %s", asleep ? "asleep (inactivity timeout)" : "awake");
}

static void master_display_power_timer_cb(lv_timer_t *timer)
{
    lv_display_t *display = (lv_display_t *)lv_timer_get_user_data(timer);
    if (display == NULL || s_display_asleep) {
        return;
    }

    const uint32_t timeout_ms = (uint32_t)SIBOS_CFG_DISPLAY_INACTIVITY_TIMEOUT_MS;
    if (timeout_ms > 0U && lv_display_get_inactive_time(display) >= timeout_ms) {
        master_display_set_asleep(true);
    }
}

static void master_display_wake_input_cb(lv_event_t *event)
{
    if (event == NULL || lv_event_get_code(event) != LV_EVENT_PRESSED ||
        !s_display_asleep) {
        return;
    }

    lv_indev_t *indev = (lv_indev_t *)lv_event_get_user_data(event);
    if (indev != NULL) {
        /* A wake touch only wakes the panel; it must not click through. */
        lv_indev_wait_release(indev);
    }
    master_display_set_asleep(false);
}

static void master_display_power_save_init(lv_display_t *display)
{
    if (display == NULL ||
        SIBOS_CFG_DISPLAY_INACTIVITY_TIMEOUT_MS <= 0 ||
        s_display_power_timer != NULL) {
        return;
    }

    /* A blank part of the screen must still be able to wake the display. */
    lv_obj_set_clickable(s_root, true);

    /* LVGL sends touch/key events to the input device before the target
     * widget. Register there so even the first press is consumed on wake. */
    for (lv_indev_t *indev = lv_indev_get_next(NULL); indev != NULL;
         indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
            (void)lv_indev_add_event_cb(
                indev, master_display_wake_input_cb, LV_EVENT_PRESSED, indev);
        }
    }

    lv_display_trigger_activity(display);
    s_display_asleep = false;
    s_display_power_timer = lv_timer_create(
        master_display_power_timer_cb, DISPLAY_POWER_IDLE_CHECK_MS, display);
    if (s_display_power_timer == NULL) {
        ESP_LOGW(TAG, "Could not create display inactivity timer");
        return;
    }

    ESP_LOGI(TAG, "Display inactivity sleep enabled: timeout=%lu ms, poll=%u ms",
             (unsigned long)SIBOS_CFG_DISPLAY_INACTIVITY_TIMEOUT_MS,
             (unsigned)DISPLAY_POWER_IDLE_CHECK_MS);
}

static void login_notification_timeout_cb(lv_timer_t *timer)
{
    (void)timer;
    if (s_login_notification != NULL) {
        lv_obj_set_hidden(s_login_notification, true);
    }
    s_login_notification_timer = NULL;
}

static void master_login_notification_create(void)
{
    if (s_root == NULL || s_login_notification != NULL) return;

    s_login_notification = lv_obj_create(s_root);
    if (s_login_notification == NULL) return;

    lv_obj_set_size(s_login_notification, lv_pct(84), 104);
    lv_obj_center(s_login_notification);
    lv_obj_set_style_bg_color(s_login_notification,
                              lv_color_hex(UI_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_login_notification, LV_OPA_90, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_login_notification,
                                  ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_border_width(s_login_notification, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(s_login_notification, 12, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_login_notification, 10, LV_PART_MAIN);
    lv_obj_set_scrollable(s_login_notification, false);
    /* This is visual-only: touch input must pass through the notification. */
    lv_obj_set_clickable(s_login_notification, false);

    s_login_notification_title = lv_label_create(s_login_notification);
    lv_obj_set_width(s_login_notification_title, lv_pct(100));
    lv_label_set_long_mode(s_login_notification_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_login_notification_title,
                               UI_FONT_SEMIBOLD(16), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_login_notification_title,
                                ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_align(s_login_notification_title, LV_ALIGN_TOP_MID, 0, 3);
    lv_obj_set_style_text_align(s_login_notification_title,
                                LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_clickable(s_login_notification_title, false);

    s_login_notification_user = lv_label_create(s_login_notification);
    lv_obj_set_width(s_login_notification_user, lv_pct(100));
    lv_label_set_long_mode(s_login_notification_user, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_login_notification_user,
                               UI_FONT_REGULAR(14), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_login_notification_user,
                                lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_login_notification_user,
                                LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(s_login_notification_user, LV_ALIGN_BOTTOM_MID, 0, -5);
    lv_obj_set_clickable(s_login_notification_user, false);

    lv_obj_set_hidden(s_login_notification, true);
}

static void master_navigation_cb(lvgl_master_page_t page, void *user_data)
{
    (void)user_data;
    lvgl_master_show_page(page);
}

void lvgl_master_create(void)
{
    if (s_root != NULL) return;

    lv_display_t *display = lv_display_get_default();
    if (display == NULL) return;

    int32_t display_width = lv_display_get_horizontal_resolution(display);
    int32_t display_height = lv_display_get_vertical_resolution(display);
    if (display_width <= SIDEBAR_COLLAPSED_WIDTH || display_height <= 0) return;

    /* Load persistent display preferences before creating localized labels. */
    ui_theme_init(display);
    ui_language_init();

    s_root = lv_obj_create(NULL);
    if (s_root == NULL) return;

    lv_obj_set_size(s_root, display_width, display_height);
    lv_obj_set_style_bg_color(s_root, lv_color_hex(UI_COLOR_BACKGROUND), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_root, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_root, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(s_root, false);

    s_page_area = lv_obj_create(s_root);
    lv_obj_set_size(s_page_area,
                    display_width - SIDEBAR_COLLAPSED_WIDTH,
                    display_height - MASTER_STATUS_BAR_HEIGHT);
    lv_obj_set_pos(s_page_area, SIDEBAR_COLLAPSED_WIDTH,
                   MASTER_STATUS_BAR_HEIGHT);
    lv_obj_set_style_bg_color(s_page_area, lv_color_hex(UI_COLOR_BACKGROUND), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_page_area, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_page_area, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_page_area, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(s_page_area, false);

    /*
     * Construct the settings overlay before the large page tree. The first
     * textarea creation forces an LVGL layout pass; doing that while the root
     * is still small avoids a long recursive layout over every page at once.
     * Yield between page constructors so the pinned Core 1 idle task can run.
     */
    status_bar_create(s_root);
    vTaskDelay(1);
    top_panel_init(s_root);
    vTaskDelay(1);
    s_pages[LVGL_MASTER_PAGE_HOME] = dashboard_screen_create(s_page_area);
    vTaskDelay(1);
    s_pages[LVGL_MASTER_PAGE_WEATHER] = weather_screen_create(s_page_area);
    if (s_pages[LVGL_MASTER_PAGE_WEATHER] != NULL) {
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_WEATHER], true);
    }
    vTaskDelay(1);
    s_pages[LVGL_MASTER_PAGE_CHARGING] = charging_screen_create(s_page_area);
    if (s_pages[LVGL_MASTER_PAGE_CHARGING] != NULL) {
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_CHARGING], true);
    }
    vTaskDelay(1);
    s_pages[LVGL_MASTER_PAGE_MAIN_BATTERY] =
        battery_screen_create(s_page_area, LVGL_BATTERY_MAIN);
    if (s_pages[LVGL_MASTER_PAGE_MAIN_BATTERY] != NULL) {
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_MAIN_BATTERY], true);
    }
    vTaskDelay(1);
    s_pages[LVGL_MASTER_PAGE_DISCHARGING] = discharging_screen_create(s_page_area);
    if (s_pages[LVGL_MASTER_PAGE_DISCHARGING] != NULL) {
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_DISCHARGING], true);
    }
    vTaskDelay(1);
    s_pages[LVGL_MASTER_PAGE_MCU_BATTERY] =
        battery_screen_create(s_page_area, LVGL_BATTERY_MCU);
    if (s_pages[LVGL_MASTER_PAGE_MCU_BATTERY] != NULL) {
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_MCU_BATTERY], true);
    }
    vTaskDelay(1);
    s_pages[LVGL_MASTER_PAGE_FILE_LISTS] = file_manager_screen_create(s_page_area);
    if (s_pages[LVGL_MASTER_PAGE_FILE_LISTS] != NULL) {
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_FILE_LISTS], true);
    }
    vTaskDelay(1);
    s_pages[LVGL_MASTER_PAGE_LOGGED_USERS] = logged_users_screen_create(s_page_area);
    if (s_pages[LVGL_MASTER_PAGE_LOGGED_USERS] != NULL) {
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_LOGGED_USERS], true);
    }
    vTaskDelay(1);
    s_pages[LVGL_MASTER_PAGE_FIRMWARE] = firmware_screen_create(s_page_area);
    if (s_pages[LVGL_MASTER_PAGE_FIRMWARE] != NULL) {
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_FIRMWARE], true);
    }
    vTaskDelay(1);
    s_pages[LVGL_MASTER_PAGE_TERMINAL] = terminal_screen_create(s_page_area);
    if (s_pages[LVGL_MASTER_PAGE_TERMINAL] != NULL) {
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_TERMINAL], true);
    }
    vTaskDelay(1);

    for (int page = 0; page < LVGL_MASTER_PAGE_COUNT; ++page) {
        if (s_pages[page] != NULL) {
            lv_obj_set_hidden(s_pages[page], page != LVGL_MASTER_PAGE_HOME);
        }
    }

    navigation_sidebar_create(&s_sidebar, s_root,
                               MASTER_STATUS_BAR_HEIGHT,
                               display_height - MASTER_STATUS_BAR_HEIGHT,
                               master_navigation_cb, NULL);
    vTaskDelay(1);
#if CONFIG_OPEN_METEO_WEATHER_ENABLE
    s_weather_timer = lv_timer_create(master_weather_update_cb, 30000U, NULL);
    master_weather_update_cb(NULL);
#endif

    /* The status bar and configuration overlay were created before the
     * page tree so their initial layout pass stays bounded. */
    master_login_notification_create();

#if defined(CONFIG_OPEN_METEO_WEATHER_ENABLE) && CONFIG_OPEN_METEO_WEATHER_ENABLE
    /*
     * Weather contains many fixed-position hourly and daily card children.
     * LVGL defers their layout while the page is hidden, which otherwise
     * makes the first Home -> Weather navigation perform the whole layout
     * recursively inside one timer-handler call. Prepare that page now,
     * before the first screen is shown, while keeping Home hidden so this
     * pass does not include the Home dashboard as well.
     */
    if (s_pages[LVGL_MASTER_PAGE_HOME] != NULL &&
        s_pages[LVGL_MASTER_PAGE_WEATHER] != NULL) {
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_HOME], true);
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_WEATHER], false);

        const uint32_t weather_layout_started_ms = lv_tick_get();
        lv_obj_update_layout(s_root);
        weather_screen_prepare_chart_view();
        const uint32_t weather_layout_elapsed_ms =
            (uint32_t)(lv_tick_get() - weather_layout_started_ms);

        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_WEATHER], true);
        lv_obj_set_hidden(s_pages[LVGL_MASTER_PAGE_HOME], false);
        /* Restore Home's deferred layout for the first visible frame. */
        lv_obj_mark_layout_as_dirty(s_pages[LVGL_MASTER_PAGE_HOME]);

        ESP_LOGI(TAG,
                 "Weather page layout prepared during startup: %lu ms",
                 (unsigned long)weather_layout_elapsed_ms);
    }
#endif

    ESP_LOGI(TAG,
             "UI object map: root=%p page_area=%p home=%p weather=%p charging=%p "
             "main_battery=%p discharging=%p mcu_battery=%p files=%p users=%p "
             "firmware=%p terminal=%p sidebar=%p login_notification=%p",
             (void *)s_root, (void *)s_page_area,
             (void *)s_pages[LVGL_MASTER_PAGE_HOME],
             (void *)s_pages[LVGL_MASTER_PAGE_WEATHER],
             (void *)s_pages[LVGL_MASTER_PAGE_CHARGING],
             (void *)s_pages[LVGL_MASTER_PAGE_MAIN_BATTERY],
             (void *)s_pages[LVGL_MASTER_PAGE_DISCHARGING],
             (void *)s_pages[LVGL_MASTER_PAGE_MCU_BATTERY],
             (void *)s_pages[LVGL_MASTER_PAGE_FILE_LISTS],
             (void *)s_pages[LVGL_MASTER_PAGE_LOGGED_USERS],
             (void *)s_pages[LVGL_MASTER_PAGE_FIRMWARE],
             (void *)s_pages[LVGL_MASTER_PAGE_TERMINAL],
             (void *)s_sidebar.root, (void *)s_login_notification);

    /* Register persistent page roots before the first palette walk. Hidden
     * pages remain dirty until first shown, then are refreshed only once per
     * theme generation. */
    for (int page = 0; page < LVGL_MASTER_PAGE_COUNT; ++page) {
        if (s_pages[page] != NULL) {
            ui_theme_register_page_root(s_pages[page]);
        }
    }

    s_active_page = LVGL_MASTER_PAGE_HOME;
    lv_screen_load(s_root);
    ui_theme_refresh();
    ui_language_refresh();
    ui_language_start_refresh();

    master_display_power_save_init(display);
}

void lvgl_master_show_page(lvgl_master_page_t page)
{
    if (s_root == NULL || page < 0 || page >= LVGL_MASTER_PAGE_COUNT ||
        s_pages[page] == NULL) return;

    /* Reject programmatic navigation as well as touch input during OTA. */
    if (firmware_screen_is_touch_locked()) {
        ESP_LOGW(TAG, "Page navigation ignored while OTA touch lock is active");
        return;
    }

    if (page != LVGL_MASTER_PAGE_FILE_LISTS) {
        file_manager_screen_lock_nvs();
    }

    for (int i = 0; i < LVGL_MASTER_PAGE_COUNT; ++i) {
        if (s_pages[i] != NULL) {
            lv_obj_set_hidden(s_pages[i], i != (int)page);
        }
    }

    s_active_page = page;
    firmware_screen_set_active(page == LVGL_MASTER_PAGE_FIRMWARE);
    terminal_screen_set_active(page == LVGL_MASTER_PAGE_TERMINAL);
#if CONFIG_OPEN_METEO_WEATHER_ENABLE
    if (page == LVGL_MASTER_PAGE_WEATHER) {
        /* Reapply the selected chart window after the page is made visible. */
        weather_screen_prepare_chart_view();
        /* Refresh the cached forecast/status when Weather becomes visible. */
        master_weather_update_cb(NULL);
    }
#endif
    navigation_sidebar_set_active(&s_sidebar, page);
    if (page == LVGL_MASTER_PAGE_FILE_LISTS) {
        file_manager_screen_refresh();
    }
    ui_theme_refresh();
    ui_language_refresh();
}

lvgl_master_page_t lvgl_master_get_active_page(void)
{
    return s_active_page;
}

void lvgl_master_set_status(const lvgl_master_status_t *status)
{
    status_bar_update(status);
    dashboard_screen_set_status(status);
}

static ui_device_status_t map_pzem_device_status(bool device_responded,
                                                  bool data_valid)
{
    if (data_valid) return UI_DEVICE_STATUS_GREEN;
    return device_responded ? UI_DEVICE_STATUS_BLUE : UI_DEVICE_STATUS_RED;
}

static ui_device_status_t map_device_status(device_status_t status,
                                             bool data_valid,
                                             uint32_t init_attempts)
{
    if (status == DEVICE_STATUS_READY && data_valid)
        return UI_DEVICE_STATUS_GREEN;
    /* READY means the communication interface initialized successfully.
     * Until a valid sample is retrieved, show BLUE. RECOVERING means the
     * last communication attempt failed, so it must return to RED. */
    (void)init_attempts;
    if (status == DEVICE_STATUS_READY)
        return UI_DEVICE_STATUS_BLUE;
    return UI_DEVICE_STATUS_RED;
}

void lvgl_master_set_device_snapshot(const device_data_snapshot_t *snapshot)
{
    if (snapshot == NULL) return;

    ui_page_set_device_status(
        UI_DEVICE_SOURCE_DS3231,
        map_device_status(snapshot->rtc_status,
                          snapshot->rtc_time_valid && snapshot->rtc_temperature_valid,
                          snapshot->rtc_init_attempts));
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_PZEM017,
        map_pzem_device_status(snapshot->pzem017_responding,
                               snapshot->pzem017_valid));
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_PZEM004T,
        map_pzem_device_status(snapshot->pzem004t_responding,
                               snapshot->pzem004t_valid));
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_INA226,
        map_device_status(snapshot->ina226_status, snapshot->ina226_valid,
                          snapshot->ina226_init_attempts));
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_SD_CARD,
        !snapshot->system.sd.enabled || !snapshot->system.sd.mounted
            ? UI_DEVICE_STATUS_RED
            : (snapshot->system.sd.valid ? UI_DEVICE_STATUS_GREEN
                                         : UI_DEVICE_STATUS_BLUE));
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_LITTLEFS,
        !snapshot->system.littlefs.partition_present || !snapshot->system.littlefs.mounted
            ? UI_DEVICE_STATUS_RED
            : (snapshot->system.littlefs.valid ? UI_DEVICE_STATUS_GREEN
                                               : UI_DEVICE_STATUS_BLUE));
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_NVS_FLASH,
        snapshot->system.nvs.valid ? UI_DEVICE_STATUS_GREEN
                                   : UI_DEVICE_STATUS_RED);

    dashboard_screen_set_system_monitor(snapshot);
    master_refresh_telemetry_history();

    /* Forward live battery measurements to their pages. State of charge stays
     * unavailable until a chemistry-specific profile is configured. */
    lvgl_master_battery_data_t main_battery = {
        .voltage_v = snapshot->pzem017.voltage_v,
        .current_a = snapshot->pzem017.current_a,
        .power_w = snapshot->pzem017.power_w,
        .energy_wh = (float)snapshot->pzem017.energy_wh,
        .state_of_charge_percent = -1.0f,
        .valid = snapshot->pzem017_valid,
        .history_values = s_main_voltage_history,
        .history_count = s_history_count,
    };
    battery_screen_set_data(LVGL_BATTERY_MAIN, &main_battery);
    navigation_sidebar_set_battery(&s_sidebar, LVGL_BATTERY_MAIN,
                                   main_battery.valid &&
                                       main_battery.state_of_charge_percent >= 0.0f,
                                   main_battery.state_of_charge_percent);

    lvgl_master_battery_data_t mcu_battery = {
        .voltage_v = snapshot->ina226.bus_voltage_v,
        .current_a = snapshot->ina226.current_a,
        .power_w = snapshot->ina226.power_w,
        .energy_wh = 0.0f,
        .state_of_charge_percent = -1.0f,
        .valid = snapshot->ina226_valid,
        .history_values = s_mcu_power_history,
        .history_count = s_history_count,
    };
    battery_screen_set_data(LVGL_BATTERY_MCU, &mcu_battery);
    lvgl_master_power_data_t discharging = {
        .voltage_v = snapshot->pzem004t.voltage_v,
        .current_a = snapshot->pzem004t.current_a,
        .power_w = snapshot->pzem004t.active_power_w,
        .energy_wh = (float)snapshot->pzem004t.energy_wh,
        .frequency_hz = snapshot->pzem004t.frequency_hz,
        .power_factor = snapshot->pzem004t.power_factor,
        .valid = snapshot->pzem004t_valid,
        .power_history_w = s_discharging_power_history,
        .history_count = s_history_count,
    };
    discharging_screen_set_data(&discharging);
    navigation_sidebar_set_battery(&s_sidebar, LVGL_BATTERY_MCU,
                                   mcu_battery.valid &&
                                       mcu_battery.state_of_charge_percent >= 0.0f,
                                   mcu_battery.state_of_charge_percent);
}

void lvgl_master_set_battery_data(lvgl_battery_id_t battery,
                                  const lvgl_master_battery_data_t *data)
{
    if (battery != LVGL_BATTERY_MAIN && battery != LVGL_BATTERY_MCU) return;

    battery_screen_set_data(battery, data);
    if (battery == LVGL_BATTERY_MAIN) {
        bool valid = data != NULL && data->valid &&
                     data->state_of_charge_percent >= 0.0f;
        navigation_sidebar_set_battery(&s_sidebar, LVGL_BATTERY_MAIN, valid,
                                       data != NULL ? data->state_of_charge_percent : -1.0f);
    } else {
        bool valid = data != NULL && data->valid &&
                     data->state_of_charge_percent >= 0.0f;
        navigation_sidebar_set_battery(&s_sidebar, LVGL_BATTERY_MCU, valid,
                                       data != NULL ? data->state_of_charge_percent : -1.0f);
    }
}

void lvgl_master_set_charging_data(const lvgl_master_power_data_t *data)
{
    charging_screen_set_data(data);
}

void lvgl_master_set_discharging_data(const lvgl_master_power_data_t *data)
{
    discharging_screen_set_data(data);
}

void lvgl_master_set_telemetry_history_missing_policy(
    telemetry_history_missing_policy_t policy)
{
    if (policy != TELEMETRY_HISTORY_MISSING_UNAVAILABLE &&
        policy != TELEMETRY_HISTORY_MISSING_ZERO) {
        return;
    }
    if (s_history_missing_policy == policy) {
        return;
    }

    s_history_missing_policy = policy;
    master_refresh_telemetry_history();
    /* The normal Core-1 snapshot pass forwards the refreshed arrays to the
     * three graph widgets without blocking the LVGL service loop. */
}

void lvgl_master_set_file_entries(const lvgl_master_file_entry_t *entries, size_t count)
{
    file_manager_screen_set_entries(entries, count);
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_SD_CARD,
        !storage_manager_sd_is_enabled() || !storage_manager_sd_is_mounted()
            ? UI_DEVICE_STATUS_RED
            : (entries != NULL && count > 0U
                   ? UI_DEVICE_STATUS_GREEN : UI_DEVICE_STATUS_BLUE));
    ui_theme_mark_page_dirty(s_pages[LVGL_MASTER_PAGE_FILE_LISTS]);
    ui_theme_refresh();
}

void lvgl_master_set_web_auth_status(bool available, bool configured)
{
    logged_users_screen_set_account_status(available, configured);
    ui_theme_mark_page_dirty(s_pages[LVGL_MASTER_PAGE_LOGGED_USERS]);
    ui_theme_refresh();
}

void lvgl_master_set_logged_users(const lvgl_master_user_entry_t *users, size_t count)
{
    logged_users_screen_set_users(users, count);
    ui_theme_mark_page_dirty(s_pages[LVGL_MASTER_PAGE_LOGGED_USERS]);
    ui_theme_refresh();
}

void lvgl_master_show_login_notification(const char *username,
                                         lvgl_master_login_state_t state,
                                         const char *role)
{
    if (s_root == NULL || username == NULL || username[0] == '\0') return;

    master_login_notification_create();
    if (s_login_notification == NULL ||
        s_login_notification_title == NULL ||
        s_login_notification_user == NULL) {
        return;
    }

    const char *title = "USER LOGIN";
    const char *role_label = "Member";
    if (role != NULL && strcmp(role, "owner") == 0) {
        role_label = "Owner";
    } else if (role != NULL && strcmp(role, "co-owner") == 0) {
        role_label = "Co-owner";
    } else if (role != NULL && strcmp(role, "admin") == 0) {
        role_label = "Administrator";
    }
    lv_color_t status_color = ui_theme_get_color(UI_THEME_COLOR_ACCENT);
    uint32_t duration_ms = LOGIN_NOTIFICATION_PENDING_MS;

    switch (state) {
    case LVGL_MASTER_LOGIN_SUCCEEDED:
        title = "USER LOGGED IN";
        status_color = ui_theme_get_color(UI_THEME_COLOR_GREEN);
        duration_ms = LOGIN_NOTIFICATION_RESULT_MS;
        break;
    case LVGL_MASTER_LOGIN_FAILED:
        title = "LOGIN REJECTED";
        status_color = lv_color_hex(UI_COLOR_RED);
        duration_ms = LOGIN_NOTIFICATION_RESULT_MS;
        break;
    case LVGL_MASTER_LOGIN_PENDING:
    default:
        title = "USER LOGGING IN";
        break;
    }

    char user_text[56];
    (void)snprintf(user_text, sizeof(user_text), "%s  -  %s",
                   username, role_label);

    lv_label_set_text(s_login_notification_title, title);
    lv_obj_set_style_text_color(s_login_notification_title,
                                status_color, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_login_notification,
                                  status_color, LV_PART_MAIN);
    lv_label_set_text(s_login_notification_user, user_text);
    lv_obj_set_hidden(s_login_notification, false);
    lv_obj_move_to_index(s_login_notification, -1);

    if (s_login_notification_timer == NULL) {
        s_login_notification_timer = lv_timer_create(
            login_notification_timeout_cb, duration_ms, NULL);
        if (s_login_notification_timer != NULL) {
            lv_timer_set_auto_delete(s_login_notification_timer, true);
            lv_timer_set_repeat_count(s_login_notification_timer, 1);
        } else {
            lv_obj_set_hidden(s_login_notification, true);
        }
    } else {
        lv_timer_set_period(s_login_notification_timer, duration_ms);
        lv_timer_set_repeat_count(s_login_notification_timer, 1);
        lv_timer_reset(s_login_notification_timer);
    }
}
