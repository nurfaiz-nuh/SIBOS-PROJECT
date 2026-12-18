#include "core1_task.h"

#include <stdint.h>

#include "device_data.h"
#include "display_port.h"
#include "graphics_tests.h"
#include "lvgl_port.hpp"
#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "lvgl_master.h"
#include "project_config.h"
#include "web_auth.h"
#include "terminal_command.h"
#include "web_server.h"
#if SIBOS_CFG_WEB_SERVER_ENABLE
#include "web_ota.h"
#endif
#include "sys_mon.h"

#include "lv_demos.h"
#include "lv_demos_ext.h"
#include "lv_examples.h"
#include "color_test.h"

static const char *TAG = "core1_task";

static int64_t s_login_perf_started_us;
static uint64_t s_login_perf_max_handler_us;
static uint64_t s_login_perf_total_handler_us;
static uint32_t s_login_perf_handler_calls;

#if CONFIG_DISPLAY_PORT_BACKEND_LGFX
static lvgl_port_perf_stats_t s_login_perf_callback_totals;
#endif

#if (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY)
static void log_core1_diagnostic_heap(const char *stage)
{
    const uint32_t internal_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    const uint32_t psram_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG,
             "DIAG CORE1 HEAP %s: internal_free=%u internal_largest=%u "
             "psram_free=%u psram_largest=%u",
             stage,
             (unsigned)heap_caps_get_free_size(internal_caps),
             (unsigned)heap_caps_get_largest_free_block(internal_caps),
             (unsigned)heap_caps_get_free_size(psram_caps),
             (unsigned)heap_caps_get_largest_free_block(psram_caps));
}
#endif

// ============================================================
// Display configuration
// ============================================================
// Keep these values aligned with the display backend's configured panel.
// Graphics tests use the actual lv_display resolution, not their own
// duplicated constants.
#define DISPLAY_PORT_H_RES CONFIG_DISPLAY_PORT_H_RES
#define DISPLAY_PORT_V_RES CONFIG_DISPLAY_PORT_V_RES
#define DISPLAY_PORT_BUFFER_COUNT 3
#define DISPLAY_PORT_BUFFER_LINES 40
#define DISPLAY_PORT_BUFFER_MEMORY DISPLAY_PORT_BUFFER_MEMORY_PSRAM
#define DISPLAY_PORT_RENDER_MODE DISPLAY_PORT_RENDER_MODE_PARTIAL
#define DISPLAY_PORT_ROTATION 0
#define DISPLAY_PORT_ENABLE_TOUCH true

static uint32_t lvgl_tick_cb(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void core1_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Core 1 task started");
#if (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY)
    log_core1_diagnostic_heap("before_lcd_init");
#endif

    lcd_init();
    const esp_app_desc_t *boot_app_desc = esp_app_get_description();
    lvgl_port_show_boot_splash(
        boot_app_desc != NULL ? boot_app_desc->version : NULL);
#if (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY)
    log_core1_diagnostic_heap("after_lcd_init");
#endif
    lv_init();
    lv_tick_set_cb(lvgl_tick_cb);

    display_port_config_t display_config = {};
    display_config.h_res = DISPLAY_PORT_H_RES;
    display_config.v_res = DISPLAY_PORT_V_RES;
    display_config.buffer_lines = DISPLAY_PORT_BUFFER_LINES;
    display_config.buffer_count = DISPLAY_PORT_BUFFER_COUNT;
    display_config.rotation = DISPLAY_PORT_ROTATION;
    display_config.enable_touch = DISPLAY_PORT_ENABLE_TOUCH;
    display_config.buffer_memory = DISPLAY_PORT_BUFFER_MEMORY;
    display_config.render_mode = DISPLAY_PORT_RENDER_MODE;

    lv_display_t *display = display_port_init(&display_config);
    if (display == NULL) {
        ESP_LOGE(TAG, "Display initialization failed");
#if SIBOS_CFG_WEB_SERVER_ENABLE
        web_ota_startup_report_ui_ready(false);
#endif
        /* Keep servicing Core 1 command requests so 'disp check' can report
         * the initialization failure rather than timing out. */
        while (true) {
#if SIBOS_CFG_TERMINAL_COMMAND_ENABLE
            terminal_command_core1_poll(false, 0, 0);
#endif
            sys_mon_sample_current_task_stack(
                SYS_MON_TASK_CORE1, SYS_MON_CORE1_TASK_STACK_SIZE_BYTES);
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }

#if (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY)
    log_core1_diagnostic_heap("after_display_port_init");
#endif

#if defined(SIBOS_CFG_GRAPHICS_TESTS_AUTO_START) && SIBOS_CFG_GRAPHICS_TESTS_AUTO_START
    esp_err_t test_err = graphics_tests_start(display);
    if (test_err != ESP_OK) {
        ESP_LOGE(TAG, "Graphics test launcher failed: %s", esp_err_to_name(test_err));
#if SIBOS_CFG_WEB_SERVER_ENABLE
        web_ota_startup_report_ui_ready(false);
#endif
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "Graphics test launcher started");
#if SIBOS_CFG_WEB_SERVER_ENABLE
    web_ota_startup_report_ui_ready(true);
#endif
#else
    lvgl_master_create();
#if SIBOS_CFG_WEB_SERVER_ENABLE
    web_ota_startup_report_ui_ready(true);
#endif
    // lv_example_gif_src();
    // lv_demo_benchmark();
    // color_test_start(display);
    ESP_LOGI(TAG, "Application UI started");
#endif
#if (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_DELAYED) || \
    (defined(SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY) && SIBOS_CFG_WIFI_MANAGER_DIAGNOSTIC_WIFI_WEB_UI_ONLY)
    log_core1_diagnostic_heap("after_app_ui_start");
#endif

    /*
     * Queue receive is non-blocking: LVGL must never wait for sensor polling.
     * This queue is single-consumer; use device_data_get_snapshot() for direct
     * latest-value reads from either core.
     */
    device_data_snapshot_t queued_snapshot = {};
#if SIBOS_CFG_WEB_SERVER_ENABLE && (!defined(SIBOS_CFG_GRAPHICS_TESTS_AUTO_START) || !SIBOS_CFG_GRAPHICS_TESTS_AUTO_START)
    int64_t last_client_refresh_us = 0;
#endif
    bool first_service_pass = true;

    /* Low-overhead rolling timing for diagnosing refresh stalls during SD IO. */
    constexpr int64_t LVGL_LOOP_DIAG_INTERVAL_US = 5000000LL;
    int64_t lvgl_diag_window_started_us = esp_timer_get_time();
    int64_t previous_handler_started_us = 0;
    uint32_t lvgl_diag_handler_count = 0U;
    uint32_t lvgl_diag_interval_count = 0U;
    uint64_t lvgl_diag_interval_total_us = 0U;
    uint64_t lvgl_diag_interval_max_us = 0U;
    uint64_t lvgl_diag_pre_handler_total_us = 0U;
    uint64_t lvgl_diag_pre_handler_max_us = 0U;
    uint64_t lvgl_diag_handler_total_us = 0U;
    uint64_t lvgl_diag_handler_max_us = 0U;

    while (true) {
        const int64_t loop_started_us = esp_timer_get_time();
        if (first_service_pass) {
            ESP_LOGI(TAG, "Core 1 entered its first display/UI service-loop pass");
        }

        bool received_snapshot = false;
        while (device_data_receive(&queued_snapshot, 0) == ESP_OK) {
            received_snapshot = true;
        }
        if (first_service_pass) {
            ESP_LOGI(TAG, "Core 1 first pass: device-data queue drained");
        }
#if !defined(SIBOS_CFG_GRAPHICS_TESTS_AUTO_START) || !SIBOS_CFG_GRAPHICS_TESTS_AUTO_START
#if SIBOS_CFG_WEB_SERVER_ENABLE
        web_auth_login_event_t login_event = {};
        while (web_auth_take_login_event(&login_event)) {
            lvgl_master_login_state_t notification_state =
                LVGL_MASTER_LOGIN_PENDING;
            switch (login_event.state) {
            case WEB_AUTH_LOGIN_EVENT_SUCCEEDED:
                notification_state = LVGL_MASTER_LOGIN_SUCCEEDED;
                break;
            case WEB_AUTH_LOGIN_EVENT_FAILED:
                notification_state = LVGL_MASTER_LOGIN_FAILED;
                break;
            case WEB_AUTH_LOGIN_EVENT_STARTED:
            default:
                notification_state = LVGL_MASTER_LOGIN_PENDING;
                break;
            }

            if (login_event.state == WEB_AUTH_LOGIN_EVENT_STARTED) {
                s_login_perf_started_us = esp_timer_get_time();
                s_login_perf_max_handler_us = 0U;
                s_login_perf_total_handler_us = 0U;
                s_login_perf_handler_calls = 0U;
#if CONFIG_DISPLAY_PORT_BACKEND_LGFX
                s_login_perf_callback_totals = {};
                lvgl_port_profile_reset();
#endif
            } else if (s_login_perf_started_us != 0) {
                const int64_t elapsed_us =
                    esp_timer_get_time() - s_login_perf_started_us;
                const uint64_t average_handler_us =
                    s_login_perf_handler_calls > 0U
                        ? s_login_perf_total_handler_us / s_login_perf_handler_calls
                        : 0U;
                ESP_LOGI(TAG,
                         "Login display timing: elapsed=%lld ms "
                         "lvgl_calls=%lu avg_handler=%llu us max_handler=%llu us",
                         (long long)(elapsed_us / 1000LL),
                         (unsigned long)s_login_perf_handler_calls,
                         (unsigned long long)average_handler_us,
                         (unsigned long long)s_login_perf_max_handler_us);
#if CONFIG_DISPLAY_PORT_BACKEND_LGFX
                const uint64_t callback_time_us =
                    s_login_perf_callback_totals.flush_total_us +
                    s_login_perf_callback_totals.touch_total_us;
                const uint64_t unaccounted_us =
                    s_login_perf_total_handler_us > callback_time_us
                        ? s_login_perf_total_handler_us - callback_time_us
                        : 0U;
                ESP_LOGI(TAG,
                         "Login callback breakdown: flushes=%lu pixels=%llu "
                         "flush_full=%lu flush_large=%lu max_area=%lux%lu/%llu px "
                         "flush_total=%llu ms flush_max=%llu ms "
                         "convert=%llu ms write=%llu ms end_write=%llu ms "
                         "touch_reads=%lu touch_total=%llu ms touch_max=%llu us "
                         "handler_unaccounted=%llu ms",
                         (unsigned long)s_login_perf_callback_totals.flush_count,
                         (unsigned long long)s_login_perf_callback_totals.flush_pixels,
                         (unsigned long)s_login_perf_callback_totals.flush_full_screen_count,
                         (unsigned long)s_login_perf_callback_totals.flush_large_area_count,
                         (unsigned long)s_login_perf_callback_totals.flush_max_area_width,
                         (unsigned long)s_login_perf_callback_totals.flush_max_area_height,
                         (unsigned long long)s_login_perf_callback_totals.flush_max_area_pixels,
                         (unsigned long long)(s_login_perf_callback_totals.flush_total_us / 1000ULL),
                         (unsigned long long)(s_login_perf_callback_totals.flush_max_us / 1000ULL),
                         (unsigned long long)(s_login_perf_callback_totals.convert_total_us / 1000ULL),
                         (unsigned long long)(s_login_perf_callback_totals.write_total_us / 1000ULL),
                         (unsigned long long)(s_login_perf_callback_totals.end_write_total_us / 1000ULL),
                         (unsigned long)s_login_perf_callback_totals.touch_read_count,
                         (unsigned long long)(s_login_perf_callback_totals.touch_total_us / 1000ULL),
                         (unsigned long long)s_login_perf_callback_totals.touch_max_us,
                         (unsigned long long)(unaccounted_us / 1000ULL));
                lvgl_port_profile_report();
#endif
                s_login_perf_started_us = 0;
            }

            lvgl_master_show_login_notification(
                login_event.username, notification_state,
                login_event.role);
        }
#endif /* SIBOS_CFG_WEB_SERVER_ENABLE */

        if (received_snapshot) {
            lvgl_master_set_device_snapshot(&queued_snapshot);
        }
#endif
        if (first_service_pass) {
            ESP_LOGI(TAG, "Core 1 first pass: login events and snapshot updates complete");
        }

#if SIBOS_CFG_WEB_SERVER_ENABLE && (!defined(SIBOS_CFG_GRAPHICS_TESTS_AUTO_START) || !SIBOS_CFG_GRAPHICS_TESTS_AUTO_START)
        const int64_t now_us = esp_timer_get_time();
        if (lvgl_master_get_active_page() == LVGL_MASTER_PAGE_LOGGED_USERS &&
            now_us - last_client_refresh_us >= 1000000LL) {
            web_server_client_t tracked[WEB_SERVER_CLIENT_LIMIT] = {};
            lvgl_master_user_entry_t visible[WEB_SERVER_CLIENT_LIMIT] = {};
            size_t client_count = 0U;
            bool account_configured = false;
            const bool account_status_available =
                web_server_get_auth_status(&account_configured) == ESP_OK;
            lvgl_master_set_web_auth_status(account_status_available,
                                            account_configured);

            if (web_server_get_clients(tracked, WEB_SERVER_CLIENT_LIMIT,
                                       &client_count) == ESP_OK) {
                for (size_t i = 0; i < client_count; ++i) {
                    visible[i].username = tracked[i].authenticated
                        ? tracked[i].username : "Visitor";
                    visible[i].role = tracked[i].authenticated
                        ? tracked[i].role : "visitor";
                    visible[i].ip_address = tracked[i].ip_address;
                    visible[i].browser = tracked[i].browser;
                    visible[i].last_seen_seconds = tracked[i].last_seen_seconds;
                    visible[i].request_count = tracked[i].request_count;
                    visible[i].session_id = tracked[i].session_id;
                    visible[i].visitor_id = tracked[i].visitor_id;
                    visible[i].administrator = tracked[i].administrator;
                    visible[i].authenticated = tracked[i].authenticated;
                    visible[i].active = tracked[i].active;
                }
                lvgl_master_set_logged_users(visible, client_count);
            }
            last_client_refresh_us = now_us;
        }
#endif
        if (first_service_pass) {
            ESP_LOGI(TAG, "Core 1 first pass: client/page refresh complete");
            ESP_LOGI(TAG, "Core 1 first pass: checking pending Core 1 command requests");
        }

        /* Core 1 owns Display/LVGL; terminal requests are optional. */
#if SIBOS_CFG_TERMINAL_COMMAND_ENABLE
        terminal_command_core1_poll(true, DISPLAY_PORT_H_RES, DISPLAY_PORT_V_RES);
#endif
        if (first_service_pass) {
            ESP_LOGI(TAG, "Core 1 first pass: command request poll complete");
        }

#if CONFIG_DISPLAY_PORT_BACKEND_LGFX
        lvgl_port_perf_reset();
#endif
        const int64_t lvgl_handler_started_us = esp_timer_get_time();
        const uint64_t pre_handler_elapsed_us =
            (uint64_t)(lvgl_handler_started_us - loop_started_us);
        if (previous_handler_started_us != 0) {
            const uint64_t handler_interval_us = (uint64_t)(
                lvgl_handler_started_us - previous_handler_started_us);
            lvgl_diag_interval_count++;
            lvgl_diag_interval_total_us += handler_interval_us;
            if (handler_interval_us > lvgl_diag_interval_max_us) {
                lvgl_diag_interval_max_us = handler_interval_us;
            }
        }
        previous_handler_started_us = lvgl_handler_started_us;

        if (first_service_pass) {
            ESP_LOGI(TAG, "Core 1 first pass: entering lv_timer_handler()");
        }
        uint32_t delay_ms = lv_timer_handler();
        const uint64_t handler_elapsed_us = (uint64_t)(
            esp_timer_get_time() - lvgl_handler_started_us);

        /*
         * Correlate slow LVGL timer-handler calls with the display callbacks
         * executed during this exact call. The callback counters are reset
         * immediately before lv_timer_handler(), so this snapshot isolates
         * LCD flush and touch-read costs for the same iteration.
         */
#if SIBOS_CFG_LVGL_DIAG_HANDLER
        if (handler_elapsed_us >= 20000U) {
#if CONFIG_DISPLAY_PORT_BACKEND_LGFX
            lvgl_port_perf_stats_t callback_stats = {};
            lvgl_port_perf_get_stats(&callback_stats);
            ESP_LOGI(TAG,
                     "Slow LVGL handler: handler=%llu us "
                     "flush_count=%lu pixels=%llu flush_total=%llu us "
                     "flush_max=%llu us max_area=%lux%lu "
                     "convert=%llu us write=%llu us end=%llu us "
                     "touch_count=%lu touch_total=%llu us touch_max=%llu us",
                     (unsigned long long)handler_elapsed_us,
                     (unsigned long)callback_stats.flush_count,
                     (unsigned long long)callback_stats.flush_pixels,
                     (unsigned long long)callback_stats.flush_total_us,
                     (unsigned long long)callback_stats.flush_max_us,
                     (unsigned long)callback_stats.flush_max_area_width,
                     (unsigned long)callback_stats.flush_max_area_height,
                     (unsigned long long)callback_stats.convert_total_us,
                     (unsigned long long)callback_stats.write_total_us,
                     (unsigned long long)callback_stats.end_write_total_us,
                     (unsigned long)callback_stats.touch_read_count,
                     (unsigned long long)callback_stats.touch_total_us,
                     (unsigned long long)callback_stats.touch_max_us);
#else
            ESP_LOGI(TAG, "Slow LVGL handler: handler=%llu us (callback breakdown unavailable for this display backend)",
                     (unsigned long long)handler_elapsed_us);
#endif
        }
#endif /* SIBOS_CFG_LVGL_DIAG_HANDLER */

        lvgl_diag_handler_count++;
        lvgl_diag_pre_handler_total_us += pre_handler_elapsed_us;
        lvgl_diag_handler_total_us += handler_elapsed_us;
        if (pre_handler_elapsed_us > lvgl_diag_pre_handler_max_us) {
            lvgl_diag_pre_handler_max_us = pre_handler_elapsed_us;
        }
        if (handler_elapsed_us > lvgl_diag_handler_max_us) {
            lvgl_diag_handler_max_us = handler_elapsed_us;
        }

        const int64_t lvgl_diag_now_us = esp_timer_get_time();
        if (lvgl_diag_now_us - lvgl_diag_window_started_us >=
            LVGL_LOOP_DIAG_INTERVAL_US) {
            const uint64_t average_interval_us = lvgl_diag_interval_count > 0U
                ? lvgl_diag_interval_total_us / lvgl_diag_interval_count : 0U;
            const uint64_t average_pre_handler_us = lvgl_diag_handler_count > 0U
                ? lvgl_diag_pre_handler_total_us / lvgl_diag_handler_count : 0U;
            const uint64_t average_handler_us = lvgl_diag_handler_count > 0U
                ? lvgl_diag_handler_total_us / lvgl_diag_handler_count : 0U;
            ESP_LOGI(TAG,
                     "LVGL loop timing: window=%lld ms calls=%lu "
                     "interval_avg=%llu us interval_max=%llu us "
                     "pre_handler_avg=%llu us pre_handler_max=%llu us "
                     "handler_avg=%llu us handler_max=%llu us",
                     (long long)((lvgl_diag_now_us - lvgl_diag_window_started_us) / 1000LL),
                     (unsigned long)lvgl_diag_handler_count,
                     (unsigned long long)average_interval_us,
                     (unsigned long long)lvgl_diag_interval_max_us,
                     (unsigned long long)average_pre_handler_us,
                     (unsigned long long)lvgl_diag_pre_handler_max_us,
                     (unsigned long long)average_handler_us,
                     (unsigned long long)lvgl_diag_handler_max_us);
            lvgl_diag_window_started_us = lvgl_diag_now_us;
            lvgl_diag_handler_count = 0U;
            lvgl_diag_interval_count = 0U;
            lvgl_diag_interval_total_us = 0U;
            lvgl_diag_interval_max_us = 0U;
            lvgl_diag_pre_handler_total_us = 0U;
            lvgl_diag_pre_handler_max_us = 0U;
            lvgl_diag_handler_total_us = 0U;
            lvgl_diag_handler_max_us = 0U;
        }

        if (first_service_pass) {
            const int64_t handler_elapsed_us =
                esp_timer_get_time() - lvgl_handler_started_us;
            ESP_LOGI(TAG,
                     "Core 1 first pass: lv_timer_handler() returned after %lld us (next=%lu ms)",
                     (long long)handler_elapsed_us,
                     (unsigned long)delay_ms);
            first_service_pass = false;
        }
        sys_mon_sample_current_task_stack(
            SYS_MON_TASK_CORE1, SYS_MON_CORE1_TASK_STACK_SIZE_BYTES);
        if (s_login_perf_started_us != 0) {
            if (handler_elapsed_us > 0U) {
                const uint64_t elapsed = handler_elapsed_us;
                s_login_perf_total_handler_us += elapsed;
                if (elapsed > s_login_perf_max_handler_us) {
                    s_login_perf_max_handler_us = elapsed;
                }
                s_login_perf_handler_calls++;
            }
#if CONFIG_DISPLAY_PORT_BACKEND_LGFX
            lvgl_port_perf_stats_t callback_stats = {};
            lvgl_port_perf_get_stats(&callback_stats);
            s_login_perf_callback_totals.flush_count += callback_stats.flush_count;
            s_login_perf_callback_totals.flush_pixels += callback_stats.flush_pixels;
            s_login_perf_callback_totals.flush_full_screen_count += callback_stats.flush_full_screen_count;
            s_login_perf_callback_totals.flush_large_area_count += callback_stats.flush_large_area_count;
            if (callback_stats.flush_max_area_pixels >
                s_login_perf_callback_totals.flush_max_area_pixels) {
                s_login_perf_callback_totals.flush_max_area_pixels =
                    callback_stats.flush_max_area_pixels;
                s_login_perf_callback_totals.flush_max_area_width =
                    callback_stats.flush_max_area_width;
                s_login_perf_callback_totals.flush_max_area_height =
                    callback_stats.flush_max_area_height;
            }
            s_login_perf_callback_totals.flush_total_us += callback_stats.flush_total_us;
            if (callback_stats.flush_max_us > s_login_perf_callback_totals.flush_max_us) {
                s_login_perf_callback_totals.flush_max_us = callback_stats.flush_max_us;
            }
            s_login_perf_callback_totals.convert_total_us += callback_stats.convert_total_us;
            s_login_perf_callback_totals.write_total_us += callback_stats.write_total_us;
            s_login_perf_callback_totals.end_write_total_us += callback_stats.end_write_total_us;
            s_login_perf_callback_totals.touch_read_count += callback_stats.touch_read_count;
            s_login_perf_callback_totals.touch_total_us += callback_stats.touch_total_us;
            if (callback_stats.touch_max_us > s_login_perf_callback_totals.touch_max_us) {
                s_login_perf_callback_totals.touch_max_us = callback_stats.touch_max_us;
            }
#endif
        }
        if (delay_ms < 1) delay_ms = 1;
        else if (delay_ms > 50) delay_ms = 50;

        /*
         * Keep the delay nonzero when the selected FreeRTOS tick rate cannot
         * represent the requested milliseconds. For example, a 100 Hz tick
         * truncates delays below 10 ms to zero; vTaskDelay(0) only yields and
         * would make the LVGL loop busy-spin.
         */
        TickType_t delay_ticks = pdMS_TO_TICKS(delay_ms);
        if (delay_ticks == 0) {
            delay_ticks = 1;
        }
        vTaskDelay(delay_ticks);
    }
}
