#include "widgets/top_panel/top_panel_config.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "sdkconfig.h"
#include "wifi_manager.h"
#include "web_server.h"
#include "device_data.h"
#include "widgets/status_bar.h"
#include "widgets/top_panel/rtc_editor.h"
#include "widgets/top_panel/temperature_source.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_components.h"

#ifndef CONFIG_DEVICES_ENABLE_DS3231
#define CONFIG_DEVICES_ENABLE_DS3231 0
#endif

#define CONFIG_MENU_ROW_X       12
#define CONFIG_MENU_ROW_WIDTH   296
#define CONFIG_MENU_ROW_HEIGHT  26
#define CONFIG_MENU_ROW_GAP     2
#define CONFIG_MENU_ROW_Y       8
#define CONFIG_FOOTER_Y         158
#define CONFIG_FOOTER_HEIGHT    31

typedef enum {
    CONFIG_PAGE_MAIN = 0,
    CONFIG_PAGE_WIFI,
    CONFIG_PAGE_WEB_SERVER,
    CONFIG_PAGE_RTC,
    CONFIG_PAGE_TEMPERATURE,
} config_page_t;

static lv_obj_t *s_main_page;
static lv_obj_t *s_wifi_page;
static lv_obj_t *s_web_server_page;
static lv_obj_t *s_rtc_page;
static lv_obj_t *s_temperature_page;

static lv_obj_t *s_web_server_ssid_label;
static lv_obj_t *s_web_server_ip_label;
static lv_obj_t *s_web_server_status_label;
static lv_obj_t *s_web_server_output_label;
static lv_obj_t *s_web_server_port_label;
static lv_obj_t *s_web_server_note_label;

static lv_obj_t *s_rtc_value_label;
static lv_obj_t *s_wifi_value_label;
static lv_obj_t *s_temperature_value_label;
static lv_obj_t *s_theme_switch;
static lv_obj_t *s_theme_value_label;
static lv_obj_t *s_temperature_rtc_option;
static lv_obj_t *s_temperature_esp_option;
static lv_obj_t *s_temperature_rtc_state;
static lv_obj_t *s_temperature_esp_state;

static lv_timer_t *s_refresh_timer;
static bool s_created;

static void config_page_style(lv_obj_t *page)
{
    lv_obj_set_size(page, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(page, 0, 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(page, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(page, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(page, false);
}

static void config_style_button(lv_obj_t *button)
{
    lv_obj_set_style_bg_color(button, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(button, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(button, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(button, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(button, 4, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(button, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_shadow_offset_y(button, 2, LV_PART_MAIN);
    lv_obj_set_style_text_color(button, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
}

static lv_obj_t *config_create_text_button(lv_obj_t *parent,
                                            int32_t x,
                                            int32_t y,
                                            int32_t width,
                                            int32_t height,
                                            const char *text,
                                            lv_event_cb_t callback,
                                            void *user_data)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, width, height);
    lv_obj_set_pos(button, x, y);
    config_style_button(button);

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_center(label);

    if (callback != NULL) {
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, user_data);
    }
    return button;
}

static void config_show_page(config_page_t page)
{
    if (!s_created) {
        return;
    }

    simple_ui_hide_keyboard();

    if (page != CONFIG_PAGE_RTC) {
        rtc_editor_close_window();
    }

    lv_obj_set_hidden(s_main_page, page != CONFIG_PAGE_MAIN);
    lv_obj_set_hidden(s_wifi_page, page != CONFIG_PAGE_WIFI);
    lv_obj_set_hidden(s_web_server_page, page != CONFIG_PAGE_WEB_SERVER);
    lv_obj_set_hidden(s_rtc_page, page != CONFIG_PAGE_RTC);
    lv_obj_set_hidden(s_temperature_page, page != CONFIG_PAGE_TEMPERATURE);

    if (page == CONFIG_PAGE_RTC) {
        rtc_editor_refresh();
    } else if (page == CONFIG_PAGE_MAIN) {
        top_panel_config_refresh();
    }
}

void top_panel_config_show_main(void)
{
    config_show_page(CONFIG_PAGE_MAIN);
}

static void config_open_wifi_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        config_show_page(CONFIG_PAGE_WIFI);
    }
}

static void config_open_web_server_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        config_show_page(CONFIG_PAGE_WEB_SERVER);
    }
}

static void config_open_rtc_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        config_show_page(CONFIG_PAGE_RTC);
    }
}

static void config_open_temperature_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        config_show_page(CONFIG_PAGE_TEMPERATURE);
    }
}

static void config_theme_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED) {
        return;
    }

    const bool dark = lv_obj_has_state(s_theme_switch, LV_STATE_CHECKED);
    ui_theme_set_mode(dark ? UI_THEME_MODE_DARK : UI_THEME_MODE_LIGHT);
    status_bar_set_theme(dark);
    if (s_theme_value_label != NULL) {
        lv_label_set_text(s_theme_value_label, dark ? "Dark" : "Light");
    }
}

static lv_obj_t *config_create_menu_row(lv_obj_t *parent,
                                        int32_t row_index,
                                        const char *symbol,
                                        const char *title,
                                        const char *value,
                                        lv_event_cb_t callback,
                                        bool disabled,
                                        lv_obj_t **value_label_out)
{
    const int32_t y = CONFIG_MENU_ROW_Y +
                      row_index * (CONFIG_MENU_ROW_HEIGHT + CONFIG_MENU_ROW_GAP);
    lv_obj_t *row = lv_button_create(parent);
    lv_obj_set_size(row, CONFIG_MENU_ROW_WIDTH, CONFIG_MENU_ROW_HEIGHT);
    lv_obj_set_pos(row, CONFIG_MENU_ROW_X, y);
    config_style_button(row);
    lv_obj_set_style_radius(row, 6, LV_PART_MAIN);

    lv_obj_t *icon = lv_label_create(row);
    lv_label_set_text(icon, symbol);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(icon,
                                lv_color_hex(disabled ? UI_COLOR_MUTED : UI_COLOR_ACCENT),
                                LV_PART_MAIN);
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, 10, 0);

    lv_obj_t *title_label = lv_label_create(row);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_font(title_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(title_label,
                                lv_color_hex(disabled ? UI_COLOR_MUTED : UI_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_set_width(title_label, 145);
    lv_obj_align(title_label, LV_ALIGN_LEFT_MID, 32, 0);

    lv_obj_t *value_label = lv_label_create(row);
    lv_obj_set_width(value_label, 112);
    lv_label_set_long_mode(value_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(value_label, value != NULL ? value : "");
    lv_obj_set_style_text_font(value_label, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(value_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(value_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(value_label, LV_ALIGN_RIGHT_MID, -9, 0);

    if (disabled || callback == NULL) {
        lv_obj_set_clickable(row, false);
        lv_obj_set_style_bg_color(row, lv_color_hex(UI_COLOR_BACKGROUND), LV_PART_MAIN);
        lv_obj_set_style_border_color(row, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
        lv_obj_set_style_shadow_width(row, 0, LV_PART_MAIN);
        lv_obj_set_style_shadow_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_text_color(row, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    } else {
        lv_obj_add_event_cb(row, callback, LV_EVENT_CLICKED, NULL);
    }

    if (value_label_out != NULL) {
        *value_label_out = value_label;
    }
    return row;
}

static void config_create_footer(lv_obj_t *parent)
{
    lv_obj_t *language_card = lv_obj_create(parent);
    lv_obj_set_size(language_card, 140, CONFIG_FOOTER_HEIGHT);
    lv_obj_set_pos(language_card, 12, CONFIG_FOOTER_Y);
    lv_obj_set_style_bg_color(language_card, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(language_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(language_card, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(language_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(language_card, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(language_card, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(language_card, false);

    lv_obj_t *language_title = lv_label_create(language_card);
    lv_label_set_text(language_title, "Language");
    lv_obj_set_style_text_font(language_title, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(language_title, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(language_title, LV_ALIGN_LEFT_MID, 2, -5);

    lv_obj_t *language_value = lv_label_create(language_card);
    lv_label_set_text(language_value, "EN / ID");
    lv_obj_set_style_text_font(language_value, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(language_value, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(language_value, LV_ALIGN_LEFT_MID, 2, 6);

    lv_obj_t *theme_card = lv_obj_create(parent);
    lv_obj_set_size(theme_card, 140, CONFIG_FOOTER_HEIGHT);
    lv_obj_set_pos(theme_card, 168, CONFIG_FOOTER_Y);
    lv_obj_set_style_bg_color(theme_card, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(theme_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(theme_card, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(theme_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(theme_card, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(theme_card, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(theme_card, false);

    lv_obj_t *theme_title = lv_label_create(theme_card);
    lv_label_set_text(theme_title, "Theme");
    lv_obj_set_style_text_font(theme_title, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(theme_title, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(theme_title, LV_ALIGN_LEFT_MID, 2, -5);

    s_theme_value_label = lv_label_create(theme_card);
    lv_label_set_text(s_theme_value_label,
                      ui_theme_get_mode() == UI_THEME_MODE_DARK ? "Dark" : "Light");
    lv_obj_set_style_text_font(s_theme_value_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_theme_value_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_theme_value_label, LV_ALIGN_LEFT_MID, 2, 6);

    s_theme_switch = lv_switch_create(theme_card);
    lv_obj_set_size(s_theme_switch, 34, 19);
    lv_obj_align(s_theme_switch, LV_ALIGN_RIGHT_MID, -2, 0);
    lv_obj_set_style_bg_color(s_theme_switch, lv_color_hex(0x64748B), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_theme_switch, lv_color_hex(0x38BDF8),
                              LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(s_theme_switch, lv_color_hex(0xEEEEEE), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_theme_switch, -2, LV_PART_KNOB);
    if (ui_theme_get_mode() == UI_THEME_MODE_DARK) {
        lv_obj_add_state(s_theme_switch, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(s_theme_switch, config_theme_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);
}

static void config_temperature_back_event_cb(lv_event_t *event)
{
    (void)event;
    top_panel_config_show_main();
}

static void config_temperature_select_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    top_panel_temperature_source_t source =
        (top_panel_temperature_source_t)(intptr_t)lv_event_get_user_data(event);
    top_panel_temperature_source_set(source);
    top_panel_config_refresh();


}

static void config_create_temperature_option(lv_obj_t *parent,
                                              int32_t y,
                                              const char *title,
                                              const char *description,
                                              top_panel_temperature_source_t source,
                                              lv_obj_t **button_out,
                                              lv_obj_t **state_label_out)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, 292, 52);
    lv_obj_set_pos(button, 14, y);
    config_style_button(button);

    lv_obj_t *title_label = lv_label_create(button);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_font(title_label, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(title_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(title_label, LV_ALIGN_TOP_LEFT, 10, 4);

    lv_obj_t *description_label = lv_label_create(button);
    lv_label_set_text(description_label, description);
    lv_obj_set_style_text_font(description_label, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(description_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(description_label, LV_ALIGN_BOTTOM_LEFT, 10, -4);

    lv_obj_t *state_label = lv_label_create(button);
    lv_obj_set_width(state_label, 70);
    lv_label_set_text(state_label, "");
    lv_obj_set_style_text_font(state_label, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(state_label, lv_color_hex(UI_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_text_align(state_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(state_label, LV_ALIGN_RIGHT_MID, -9, 0);

    lv_obj_add_event_cb(button, config_temperature_select_event_cb,
                        LV_EVENT_CLICKED, (void *)(intptr_t)source);

    if (button_out != NULL) {
        *button_out = button;
    }
    if (state_label_out != NULL) {
        *state_label_out = state_label;
    }
}

static void config_create_temperature_page(lv_obj_t *parent)
{
    s_temperature_page = lv_obj_create(parent);
    config_page_style(s_temperature_page);

    config_create_text_button(s_temperature_page, 8, 4, 56, 24,
                              LV_SYMBOL_LEFT " BACK",
                              config_temperature_back_event_cb, NULL);

    lv_obj_t *title = lv_label_create(s_temperature_page);
    lv_label_set_text(title, "TEMPERATURE SOURCE");
    lv_obj_set_width(title, lv_pct(100));
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    config_create_temperature_option(s_temperature_page, 54,
                                    "DS3231 RTC", "TEMPERATURE FROM THE EXTERNAL RTC",
                                    TOP_PANEL_TEMPERATURE_RTC_DS3231,
                                    &s_temperature_rtc_option,
                                    &s_temperature_rtc_state);

    config_create_temperature_option(s_temperature_page, 122,
                                    "ESP32-S3", "INTERNAL SILICON / DIE TEMPERATURE",
                                    TOP_PANEL_TEMPERATURE_ESP32_S3,
                                    &s_temperature_esp_option,
                                    &s_temperature_esp_state);

    lv_obj_t *note = lv_label_create(s_temperature_page);
    lv_label_set_text(note, "TAP A SOURCE TO USE IT IN THE STATUS BAR.");
    lv_obj_set_width(note, lv_pct(100));
    lv_obj_set_style_text_font(note, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(note, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(note, LV_ALIGN_BOTTOM_MID, 0, -8);

    lv_obj_set_hidden(s_temperature_page, true);
}

static void config_create_main_page(lv_obj_t *parent)
{
    s_main_page = lv_obj_create(parent);
    config_page_style(s_main_page);

    (void)config_create_menu_row(s_main_page, 0, LV_SYMBOL_EDIT,
                                 "Edit date & time", "RTC unavailable",
                                 config_open_rtc_event_cb, false,
                                 &s_rtc_value_label);
    (void)config_create_menu_row(s_main_page, 1, LV_SYMBOL_WIFI,
                                 "Connect to Wi-Fi", "Not connected",
                                 config_open_wifi_event_cb, false,
                                 &s_wifi_value_label);
    (void)config_create_menu_row(s_main_page, 2, LV_SYMBOL_GPS,
                                 "Web server", "Backend pending",
                                 config_open_web_server_event_cb, false,
                                 NULL);
    (void)config_create_menu_row(s_main_page, 3, LV_SYMBOL_CHARGE,
                                 "Temperature sensor", "DS3231",
                                 config_open_temperature_event_cb, false,
                                 &s_temperature_value_label);
    (void)config_create_menu_row(s_main_page, 4, LV_SYMBOL_BLUETOOTH,
                                 "Bluetooth", "Unavailable",
                                 NULL, true, NULL);

    config_create_footer(s_main_page);
}

static void config_web_server_back_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        top_panel_config_show_main();
    }
}

static void config_update_web_server_page(void)
{
    if (s_web_server_page == NULL) {
        return;
    }

    wifi_manager_status_t wifi_status = {0};
    const esp_err_t wifi_error = wifi_manager_get_status(&wifi_status);
    const bool wifi_connected =
        wifi_error == ESP_OK &&
        wifi_status.state == WIFI_MANAGER_STATE_CONNECTED;

    if (wifi_error != ESP_OK) {
        lv_label_set_text(s_web_server_ssid_label, "Wi-Fi status unavailable");
        lv_label_set_text(s_web_server_ip_label, "IP address unavailable");
    } else {
        if (wifi_connected && wifi_status.ssid[0] != '\0') {
            lv_label_set_text(s_web_server_ssid_label, wifi_status.ssid);
        } else if (wifi_status.state == WIFI_MANAGER_STATE_CONNECTING ||
                   wifi_status.state == WIFI_MANAGER_STATE_OBTAINING_IP) {
            lv_label_set_text(s_web_server_ssid_label, "Connecting to Wi-Fi...");
        } else if (wifi_status.state == WIFI_MANAGER_STATE_DISABLED) {
            lv_label_set_text(s_web_server_ssid_label, "Wi-Fi disabled");
        } else {
            lv_label_set_text(s_web_server_ssid_label, "Not connected");
        }

        if (wifi_connected && wifi_status.ip_address[0] != '\0') {
            lv_label_set_text(s_web_server_ip_label, wifi_status.ip_address);
        } else if (wifi_status.state == WIFI_MANAGER_STATE_CONNECTING ||
                   wifi_status.state == WIFI_MANAGER_STATE_OBTAINING_IP) {
            lv_label_set_text(s_web_server_ip_label, "Waiting for IP address...");
        } else {
            lv_label_set_text(s_web_server_ip_label, "Connect Wi-Fi to obtain an IP");
        }
    }

    web_server_status_t server_status = {0};
    const esp_err_t server_error = web_server_get_status(&server_status);
    const char *server_text = "STARTING...";
    uint32_t server_color = UI_COLOR_ORANGE;

    if (server_error == ESP_OK) {
        switch (server_status.state) {
        case WEB_SERVER_STATE_RUNNING:
            server_text = "HTTP LISTENING";
            server_color = 0x00C853;
            break;
        case WEB_SERVER_STATE_WAITING_FOR_WIFI:
            server_text = "WAITING FOR WI-FI";
            server_color = UI_COLOR_ORANGE;
            break;
        case WEB_SERVER_STATE_STOPPED:
            server_text = "SERVER STOPPED";
            server_color = UI_COLOR_MUTED;
            break;
        case WEB_SERVER_STATE_ERROR:
            server_text = "SERVER ERROR";
            server_color = 0xFF3333;
            break;
        case WEB_SERVER_STATE_DISABLED:
        default:
            server_text = "SERVER DISABLED";
            server_color = UI_COLOR_MUTED;
            break;
        }

        char port_text[8];
        (void)snprintf(port_text, sizeof(port_text), "%u",
                       (unsigned)server_status.port);
        lv_label_set_text(s_web_server_port_label, port_text);

        if (server_status.state == WEB_SERVER_STATE_DISABLED) {
            lv_label_set_text(s_web_server_output_label, "GPIO 16: N/A");
            lv_obj_set_style_text_color(s_web_server_output_label,
                                        lv_color_hex(UI_COLOR_MUTED),
                                        LV_PART_MAIN);
        } else {
            char output_text[32];
            (void)snprintf(output_text, sizeof(output_text), "GPIO %d: %s",
                           server_status.gpio_num,
                           server_status.output_on ? "ON" : "OFF");
            lv_label_set_text(s_web_server_output_label, output_text);
            lv_obj_set_style_text_color(
                s_web_server_output_label,
                lv_color_hex(server_status.output_on ? 0x00C853 : UI_COLOR_MUTED),
                LV_PART_MAIN);
        }
    } else {
        lv_label_set_text(s_web_server_port_label, "--");
        lv_label_set_text(s_web_server_output_label, "GPIO 16: --");
        lv_obj_set_style_text_color(s_web_server_output_label,
                                    lv_color_hex(UI_COLOR_MUTED),
                                    LV_PART_MAIN);
    }

    lv_label_set_text(s_web_server_status_label, server_text);
    lv_obj_set_style_text_color(s_web_server_status_label,
                                lv_color_hex(server_color), LV_PART_MAIN);

    if (server_error == ESP_OK &&
        server_status.state == WEB_SERVER_STATE_RUNNING &&
        server_status.ip_address[0] != '\0') {
        char url_text[64];
        if (server_status.port == 80) {
            (void)snprintf(url_text, sizeof(url_text), "BROWSER: http://%s",
                           server_status.ip_address);
        } else {
            (void)snprintf(url_text, sizeof(url_text), "BROWSER: http://%s:%u",
                           server_status.ip_address, (unsigned)server_status.port);
        }
        lv_label_set_text(s_web_server_note_label, url_text);
    } else if (server_error == ESP_OK &&
               server_status.state == WEB_SERVER_STATE_WAITING_FOR_WIFI) {
        lv_label_set_text(s_web_server_note_label,
                          "CONNECT WI-FI — HTTP AUTO-STARTS AFTER DHCP");
    } else if (server_error == ESP_OK &&
               server_status.state == WEB_SERVER_STATE_STOPPED) {
        lv_label_set_text(s_web_server_note_label,
                          "SERVER STOPPED — RESTART VIA API");
    } else {
        lv_label_set_text(s_web_server_note_label,
                          "HTTP CONTROLS ARE AVAILABLE ON THE LOCAL WI-FI");
    }
}

static void config_create_web_server_page(lv_obj_t *parent)
{
    s_web_server_page = lv_obj_create(parent);
    config_page_style(s_web_server_page);

    config_create_text_button(s_web_server_page, 8, 4, 56, 24,
                              LV_SYMBOL_LEFT " BACK",
                              config_web_server_back_event_cb, NULL);

    lv_obj_t *title = lv_label_create(s_web_server_page);
    lv_label_set_text(title, "WEB SERVER");
    lv_obj_set_width(title, lv_pct(100));
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    lv_obj_t *service_card = lv_obj_create(s_web_server_page);
    lv_obj_set_size(service_card, 292, 44);
    lv_obj_set_pos(service_card, 14, 42);
    lv_obj_set_style_bg_color(service_card, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(service_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(service_card, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(service_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(service_card, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(service_card, 6, LV_PART_MAIN);
    lv_obj_set_scrollable(service_card, false);

    lv_obj_t *service_title = lv_label_create(service_card);
    lv_label_set_text(service_title, "SERVER STATUS");
    lv_obj_set_style_text_font(service_title, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(service_title, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(service_title, LV_ALIGN_TOP_LEFT, 2, 0);

    s_web_server_status_label = lv_label_create(service_card);
    lv_label_set_text(s_web_server_status_label, "STARTING...");
    lv_obj_set_style_text_font(s_web_server_status_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_status_label, lv_color_hex(UI_COLOR_ORANGE), LV_PART_MAIN);
    lv_obj_align(s_web_server_status_label, LV_ALIGN_TOP_RIGHT, -2, 0);

    lv_obj_t *service_note = lv_label_create(service_card);
    lv_label_set_text(service_note, "AUTO-STARTS WHEN WI-FI RECEIVES AN IP");
    lv_obj_set_style_text_font(service_note, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(service_note, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(service_note, LV_ALIGN_BOTTOM_LEFT, 2, -1);

    lv_obj_t *network_card = lv_obj_create(s_web_server_page);
    lv_obj_set_size(network_card, 292, 58);
    lv_obj_set_pos(network_card, 14, 94);
    lv_obj_set_style_bg_color(network_card, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(network_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(network_card, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(network_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(network_card, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(network_card, 6, LV_PART_MAIN);
    lv_obj_set_scrollable(network_card, false);

    lv_obj_t *network_title = lv_label_create(network_card);
    lv_label_set_text(network_title, "WI-FI NETWORK");
    lv_obj_set_style_text_font(network_title, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(network_title, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(network_title, LV_ALIGN_TOP_LEFT, 2, 0);

    s_web_server_ssid_label = lv_label_create(network_card);
    lv_obj_set_width(s_web_server_ssid_label, 270);
    lv_label_set_long_mode(s_web_server_ssid_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_web_server_ssid_label, "Not connected");
    lv_obj_set_style_text_font(s_web_server_ssid_label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_ssid_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_web_server_ssid_label, LV_ALIGN_TOP_LEFT, 2, 14);

    s_web_server_ip_label = lv_label_create(network_card);
    lv_obj_set_width(s_web_server_ip_label, 270);
    lv_label_set_long_mode(s_web_server_ip_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_web_server_ip_label, "Connect Wi-Fi to obtain an IP");
    lv_obj_set_style_text_font(s_web_server_ip_label, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_ip_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(s_web_server_ip_label, LV_ALIGN_BOTTOM_LEFT, 2, 0);

    lv_obj_t *port_card = lv_obj_create(s_web_server_page);
    lv_obj_set_size(port_card, 140, 34);
    lv_obj_set_pos(port_card, 14, 160);
    lv_obj_set_style_bg_color(port_card, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(port_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(port_card, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(port_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(port_card, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(port_card, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(port_card, false);

    lv_obj_t *port_title = lv_label_create(port_card);
    lv_label_set_text(port_title, "HTTP PORT");
    lv_obj_set_style_text_font(port_title, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(port_title, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(port_title, LV_ALIGN_TOP_LEFT, 1, 0);

    s_web_server_port_label = lv_label_create(port_card);
    lv_label_set_text(s_web_server_port_label, "80");
    lv_obj_set_style_text_font(s_web_server_port_label, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_port_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_web_server_port_label, LV_ALIGN_RIGHT_MID, -3, 0);

    lv_obj_t *control_card = lv_obj_create(s_web_server_page);
    lv_obj_set_size(control_card, 140, 34);
    lv_obj_set_pos(control_card, 166, 160);
    lv_obj_set_style_bg_color(control_card, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(control_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(control_card, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(control_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(control_card, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(control_card, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(control_card, false);

    lv_obj_t *control_title = lv_label_create(control_card);
    lv_label_set_text(control_title, "BOARD OUTPUT");
    lv_obj_set_style_text_font(control_title, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(control_title, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(control_title, LV_ALIGN_TOP_LEFT, 1, 0);

    s_web_server_output_label = lv_label_create(control_card);
    lv_label_set_text(s_web_server_output_label, "GPIO 16: OFF");
    lv_obj_set_style_text_font(s_web_server_output_label, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_output_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(s_web_server_output_label, LV_ALIGN_RIGHT_MID, -3, 0);

    s_web_server_note_label = lv_label_create(s_web_server_page);
    lv_label_set_text(s_web_server_note_label, "CONNECT WI-FI — HTTP AUTO-STARTS AFTER DHCP");
    lv_obj_set_width(s_web_server_note_label, 302);
    lv_label_set_long_mode(s_web_server_note_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_web_server_note_label, &lv_font_montserrat_8, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_note_label, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_web_server_note_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(s_web_server_note_label, LV_ALIGN_BOTTOM_MID, 0, -2);

    lv_obj_set_hidden(s_web_server_page, true);
}

static void config_wifi_back_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }
    simple_ui_hide_keyboard();
    top_panel_config_show_main();
}

static void config_create_wifi_page(lv_obj_t *parent,
                                    simple_ui_connect_cb_t connect_cb)
{
    s_wifi_page = lv_obj_create(parent);
    config_page_style(s_wifi_page);
    simple_ui_create(s_wifi_page, connect_cb);

    config_create_text_button(s_wifi_page, 8, 4, 56, 24,
                              LV_SYMBOL_LEFT " BACK",
                              config_wifi_back_event_cb, NULL);
    lv_obj_set_hidden(s_wifi_page, true);
}

static void config_rtc_back_cb(void *user_data)
{
    (void)user_data;
    top_panel_config_show_main();
}

static void config_create_rtc_page(lv_obj_t *parent)
{
    s_rtc_page = rtc_editor_create(parent, config_rtc_back_cb, NULL);
}

static void config_update_temperature_page(void)
{
    const top_panel_temperature_source_t selected =
        top_panel_temperature_source_get();
    float rtc_temperature = 0.0f;
    float esp_temperature = 0.0f;
    bool rtc_available = false;
    bool esp_available = false;

    top_panel_temperature_source_t previous = selected;
    top_panel_temperature_source_set(TOP_PANEL_TEMPERATURE_RTC_DS3231);
    rtc_available = top_panel_temperature_read(&rtc_temperature) == ESP_OK;
    top_panel_temperature_source_set(TOP_PANEL_TEMPERATURE_ESP32_S3);
    esp_available = top_panel_temperature_read(&esp_temperature) == ESP_OK;
    top_panel_temperature_source_set(previous);

    if (s_temperature_rtc_state != NULL) {
        lv_label_set_text(s_temperature_rtc_state,
                          selected == TOP_PANEL_TEMPERATURE_RTC_DS3231
                              ? "Selected"
                              : (rtc_available ? "Available" : "Unavailable"));
    }
    if (s_temperature_esp_state != NULL) {
        lv_label_set_text(s_temperature_esp_state,
                          selected == TOP_PANEL_TEMPERATURE_ESP32_S3
                              ? "Selected"
                              : (esp_available ? "Available" : "Unavailable"));
    }

    if (s_temperature_rtc_option != NULL) {
        lv_obj_set_style_border_color(s_temperature_rtc_option,
                                       lv_color_hex(selected == TOP_PANEL_TEMPERATURE_RTC_DS3231
                                                        ? UI_COLOR_ACCENT : UI_COLOR_BORDER),
                                       LV_PART_MAIN);
    }
    if (s_temperature_esp_option != NULL) {
        lv_obj_set_style_border_color(s_temperature_esp_option,
                                       lv_color_hex(selected == TOP_PANEL_TEMPERATURE_ESP32_S3
                                                        ? UI_COLOR_ACCENT : UI_COLOR_BORDER),
                                       LV_PART_MAIN);
    }
}

void top_panel_config_refresh(void)
{
    if (!s_created) {
        return;
    }

    wifi_manager_status_t wifi_status = {0};
    esp_err_t wifi_error = wifi_manager_get_status(&wifi_status);
    if (wifi_error == ESP_OK) {
        const bool connected = (wifi_status.state == WIFI_MANAGER_STATE_CONNECTED);
        const bool connecting =
            (wifi_status.state == WIFI_MANAGER_STATE_CONNECTING ||
             wifi_status.state == WIFI_MANAGER_STATE_OBTAINING_IP);

        char wifi_text[WIFI_MANAGER_SSID_MAX_LEN + 8];
        if (connected && wifi_status.ssid[0] != '\0') {
            (void)snprintf(wifi_text, sizeof(wifi_text), "%s", wifi_status.ssid);
        } else if (connecting) {
            (void)snprintf(wifi_text, sizeof(wifi_text), "Connecting...");
        } else {
            (void)snprintf(wifi_text, sizeof(wifi_text), "Not connected");
        }
        if (s_wifi_value_label != NULL) {
            lv_label_set_text(s_wifi_value_label, wifi_text);
        }

        const char *wifi_message = wifi_manager_status_message(&wifi_status);
        simple_ui_wifi_status_t ui_status = SIMPLE_UI_WIFI_IDLE;
        if (connected) {
            ui_status = SIMPLE_UI_WIFI_CONNECTED;
        } else if (connecting) {
            ui_status = SIMPLE_UI_WIFI_BUSY;
        } else if (wifi_status.state == WIFI_MANAGER_STATE_FAILED ||
                   wifi_status.state == WIFI_MANAGER_STATE_DISABLED) {
            ui_status = SIMPLE_UI_WIFI_ERROR;
        }
        status_bar_set_wifi_state(connected, connecting);
        simple_ui_set_wifi_status(wifi_message, ui_status);
    } else {
        if (s_wifi_value_label != NULL) {
            lv_label_set_text(s_wifi_value_label, "Unavailable");
        }
        simple_ui_set_wifi_status("Wi-Fi status is unavailable.",
                                  SIMPLE_UI_WIFI_ERROR);
        status_bar_set_wifi_state(false, false);
    }

    struct tm rtc_time = {0};
    esp_err_t rtc_error = rtc_editor_get_current_time(&rtc_time);
    if (rtc_error == ESP_OK) {
        char time_text[12];
        char date_text[20];
        (void)strftime(time_text, sizeof(time_text), "%H:%M", &rtc_time);
        (void)strftime(date_text, sizeof(date_text), "%d %b", &rtc_time);
        if (s_rtc_value_label != NULL) {
            char summary[32];
            (void)strftime(summary, sizeof(summary), "%H:%M  %d/%m/%Y",
                            &rtc_time);
            lv_label_set_text(s_rtc_value_label, summary);
        }
        status_bar_set_datetime(time_text, date_text);
    } else {
        if (s_rtc_value_label != NULL) {
            lv_label_set_text(s_rtc_value_label, "RTC unavailable");
        }
        status_bar_clear_datetime_override();
    }

    float temperature = 0.0f;
    esp_err_t temperature_error = top_panel_temperature_read(&temperature);
    if (temperature_error == ESP_OK) {
        char summary[40];
        (void)snprintf(summary, sizeof(summary), "%s  %.1f°C",
                       top_panel_temperature_source_name(
                           top_panel_temperature_source_get()),
                       (double)temperature);
        if (s_temperature_value_label != NULL) {
            lv_label_set_text(s_temperature_value_label, summary);
        }
        status_bar_set_temperature(true, temperature);
    } else {
        if (s_temperature_value_label != NULL) {
            char summary[40];
            (void)snprintf(summary, sizeof(summary), "%s unavailable",
                           top_panel_temperature_source_name(
                               top_panel_temperature_source_get()));
            lv_label_set_text(s_temperature_value_label, summary);
        }
        status_bar_set_temperature(false, 0.0f);
    }

    config_update_temperature_page();
    config_update_web_server_page();

    if (s_rtc_page != NULL &&
        !lv_obj_is_hidden(s_rtc_page)) {
        rtc_editor_refresh();
    }
}

static void config_refresh_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    top_panel_config_refresh();
}

void top_panel_config_create(lv_obj_t *parent,
                             simple_ui_connect_cb_t connect_cb)
{
    if (parent == NULL || s_created) {
        return;
    }

    top_panel_temperature_source_init();

    config_create_main_page(parent);
    config_create_wifi_page(parent, connect_cb);
    config_create_web_server_page(parent);
    config_create_rtc_page(parent);
    config_create_temperature_page(parent);

    s_created = true;
    top_panel_config_refresh();
    if (s_refresh_timer == NULL) {
        s_refresh_timer = lv_timer_create(config_refresh_timer_cb, 1000, NULL);
    }
}
