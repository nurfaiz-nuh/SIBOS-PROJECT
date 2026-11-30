#include "lvgl_master.h"

#include "screens/dashboard_screen.h"
#include "screens/battery_screen.h"
#include "screens/charging_screen.h"
#include "screens/discharging_screen.h"
#include "screens/file_manager_screen.h"
#include "screens/logged_users_screen.h"
#include "widgets/navigation_sidebar.h"
#include "widgets/top_panel.h"
#include "widgets/status_bar.h"
#include "widgets/top_panel/top_panel_config.h"
#include "widgets/ui_components.h"
#include "device_data.h"
#include "sdkconfig.h"
#if defined(CONFIG_DEVICES_ENABLE_SD_CARD) && CONFIG_DEVICES_ENABLE_SD_CARD
#include "sd_card.h"
#endif
#include "widgets/ui_theme.h"

#include <stddef.h>

#define SIDEBAR_COLLAPSED_WIDTH 38
#define MASTER_STATUS_BAR_HEIGHT 25

static lv_obj_t *s_root;
static lv_obj_t *s_page_area;
static lv_obj_t *s_pages[LVGL_MASTER_PAGE_COUNT];
static navigation_sidebar_t s_sidebar;
static lvgl_master_page_t s_active_page = LVGL_MASTER_PAGE_HOME;
#if defined(CONFIG_DEVICES_ENABLE_SD_CARD) && CONFIG_DEVICES_ENABLE_SD_CARD
static bool s_sd_data_retrieved;
#endif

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

    /* Start in Dark mode to preserve the existing UI appearance. */
    ui_theme_init(display);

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

    s_pages[LVGL_MASTER_PAGE_HOME] = dashboard_screen_create(s_page_area);
    s_pages[LVGL_MASTER_PAGE_CHARGING] = charging_screen_create(s_page_area);
    s_pages[LVGL_MASTER_PAGE_MAIN_BATTERY] =
        battery_screen_create(s_page_area, LVGL_BATTERY_MAIN);
    s_pages[LVGL_MASTER_PAGE_DISCHARGING] = discharging_screen_create(s_page_area);
    s_pages[LVGL_MASTER_PAGE_MCU_BATTERY] =
        battery_screen_create(s_page_area, LVGL_BATTERY_MCU);
    s_pages[LVGL_MASTER_PAGE_FILE_LISTS] = file_manager_screen_create(s_page_area);
    s_pages[LVGL_MASTER_PAGE_LOGGED_USERS] = logged_users_screen_create(s_page_area);

    for (int page = 0; page < LVGL_MASTER_PAGE_COUNT; ++page) {
        if (s_pages[page] != NULL) {
            lv_obj_set_hidden(s_pages[page], page != LVGL_MASTER_PAGE_HOME);
        }
    }

    navigation_sidebar_create(&s_sidebar, s_root,
                               MASTER_STATUS_BAR_HEIGHT,
                               display_height - MASTER_STATUS_BAR_HEIGHT,
                               master_navigation_cb, NULL);

    /* The status bar belongs to the master screen only. The configuration
     * drawer is a separate overlay and does not create its own status bar. */
    status_bar_create(s_root);
    top_panel_init(s_root);

    s_active_page = LVGL_MASTER_PAGE_HOME;
    lv_screen_load(s_root);
    ui_theme_refresh();
}

void lvgl_master_show_page(lvgl_master_page_t page)
{
    if (s_root == NULL || page < 0 || page >= LVGL_MASTER_PAGE_COUNT ||
        s_pages[page] == NULL) return;

    for (int i = 0; i < LVGL_MASTER_PAGE_COUNT; ++i) {
        if (s_pages[i] != NULL) {
            lv_obj_set_hidden(s_pages[i], i != (int)page);
        }
    }

    s_active_page = page;
    navigation_sidebar_set_active(&s_sidebar, page);
    ui_theme_refresh();
}

lvgl_master_page_t lvgl_master_get_active_page(void)
{
    return s_active_page;
}

void lvgl_master_set_status(const lvgl_master_status_t *status)
{
    status_bar_update(status);
    dashboard_screen_set_status(status);
    ui_theme_refresh();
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
        map_device_status(snapshot->pzem017_status, snapshot->pzem017_valid,
                          snapshot->pzem017_init_attempts));
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_PZEM004T,
        map_device_status(snapshot->pzem004t_status, snapshot->pzem004t_valid,
                          snapshot->pzem004t_init_attempts));
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_INA226,
        map_device_status(snapshot->ina226_status, snapshot->ina226_valid,
                          snapshot->ina226_init_attempts));
#if defined(CONFIG_DEVICES_ENABLE_SD_CARD) && CONFIG_DEVICES_ENABLE_SD_CARD
    /* Mounted means the storage interface is reachable; a file-list update
     * promotes it to GREEN once data has actually been retrieved. */
    ui_page_set_device_status(UI_DEVICE_SOURCE_SD_CARD,
                              !sd_card_is_mounted()
                                  ? UI_DEVICE_STATUS_RED
                                  : (s_sd_data_retrieved
                                         ? UI_DEVICE_STATUS_GREEN
                                         : UI_DEVICE_STATUS_BLUE));
#else
    ui_page_set_device_status(UI_DEVICE_SOURCE_SD_CARD, UI_DEVICE_STATUS_RED);
#endif
    /* NVS Flash remains a RED placeholder until its integration exists.
     * The File Lists indicator currently represents the SD Card only. */
}

void lvgl_master_set_battery_data(lvgl_battery_id_t battery,
                                  const lvgl_master_battery_data_t *data)
{
    if (battery != LVGL_BATTERY_MAIN && battery != LVGL_BATTERY_MCU) return;

    battery_screen_set_data(battery, data);
    if (battery == LVGL_BATTERY_MAIN) {
        dashboard_screen_set_battery(data);
    } else {
        bool valid = data != NULL && data->valid;
        navigation_sidebar_set_mcu_battery(&s_sidebar, valid,
                                           data != NULL ? data->state_of_charge_percent : 0.0f);
    }
    ui_theme_refresh();
}

void lvgl_master_set_charging_data(const lvgl_master_power_data_t *data)
{
    charging_screen_set_data(data);
    ui_theme_refresh();
}

void lvgl_master_set_discharging_data(const lvgl_master_power_data_t *data)
{
    discharging_screen_set_data(data);
    ui_theme_refresh();
}

void lvgl_master_set_file_entries(const lvgl_master_file_entry_t *entries, size_t count)
{
    file_manager_screen_set_entries(entries, count);
#if defined(CONFIG_DEVICES_ENABLE_SD_CARD) && CONFIG_DEVICES_ENABLE_SD_CARD
    s_sd_data_retrieved = (entries != NULL);
    ui_page_set_device_status(UI_DEVICE_SOURCE_SD_CARD,
                              !sd_card_is_mounted()
                                  ? UI_DEVICE_STATUS_RED
                                  : (s_sd_data_retrieved
                                         ? UI_DEVICE_STATUS_GREEN
                                         : UI_DEVICE_STATUS_BLUE));
#else
    ui_page_set_device_status(UI_DEVICE_SOURCE_SD_CARD, UI_DEVICE_STATUS_RED);
#endif
    ui_theme_refresh();
}

void lvgl_master_set_web_auth_status(bool available, bool configured)
{
    logged_users_screen_set_account_status(available, configured);
    ui_theme_refresh();
}

void lvgl_master_set_logged_users(const lvgl_master_user_entry_t *users, size_t count)
{
    logged_users_screen_set_users(users, count);
    ui_theme_refresh();
}
