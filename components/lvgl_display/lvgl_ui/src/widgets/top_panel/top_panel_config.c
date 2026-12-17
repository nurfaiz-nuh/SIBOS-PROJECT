#include "widgets/top_panel/top_panel_config.h"
#include "widgets/ui_fonts.h"

#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <time.h>

#include "project_config.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "wifi_manager.h"
#include "web_server.h"
#include "device_data.h"
#include "device_monitor.h"
#include "widgets/status_bar.h"
#include "widgets/top_panel/rtc_editor.h"
#include "widgets/top_panel/temperature_source.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_theme_config.h"
#include "widgets/ui_language.h"
#include "widgets/ui_time_format.h"
#include "widgets/ui_components.h"

static const char *TAG = "top_panel_config";


#define CONFIG_MENU_ROW_X       12
#define CONFIG_MENU_ROW_WIDTH   296
#define CONFIG_MENU_ROW_HEIGHT  26
#define CONFIG_MENU_ROW_GAP     2
#define CONFIG_MENU_ROW_Y       8
#define CONFIG_FOOTER_Y         158
#define CONFIG_FOOTER_HEIGHT    31

/* Saved-network popup layout tuning (all values are pixels).
 * Increase ROW_HEIGHT for taller touch targets; ROW_GAP controls separation.
 * ROW_PADDING_X/Y controls the SSID inset and the button's vertical inset.
 * The list scrolls when five rows no longer fit in its visible area.
 */
#define CONFIG_SAVED_NETWORK_ROW_WIDTH          286
#define CONFIG_SAVED_NETWORK_ROW_HEIGHT         33
#define CONFIG_SAVED_NETWORK_ROW_GAP            4
#define CONFIG_SAVED_NETWORK_ROW_PADDING_X      7
#define CONFIG_SAVED_NETWORK_ROW_PADDING_Y      7
#define CONFIG_SAVED_NETWORK_ROW_CONTROL_GAP    6
#define CONFIG_SAVED_NETWORK_CONNECT_MIN_WIDTH  70
#define CONFIG_SAVED_NETWORK_BUTTON_TEXT_PAD    12
#define CONFIG_SAVED_NETWORK_REMOVE_WIDTH       25
#define CONFIG_SAVED_NETWORK_REMOVE_X           (CONFIG_SAVED_NETWORK_ROW_WIDTH - CONFIG_SAVED_NETWORK_ROW_PADDING_X - CONFIG_SAVED_NETWORK_REMOVE_WIDTH)
#define CONFIG_SAVED_NETWORK_BUTTON_HEIGHT      (CONFIG_SAVED_NETWORK_ROW_HEIGHT - (2 * CONFIG_SAVED_NETWORK_ROW_PADDING_Y))
#define CONFIG_SAVED_NETWORK_LIST_HEIGHT        147

/* Network-time popup vertical tuning. Negative values move the readout up. */
#define CONFIG_NETWORK_TIME_VALUE_Y_OFFSET     (-20)
#define CONFIG_NETWORK_TIME_STATUS_Y_OFFSET    5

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
static lv_obj_t *s_temperature_title_label;
static lv_obj_t *s_theme_switch;
static lv_obj_t *s_theme_value_label;
static lv_obj_t *s_language_switch;
static lv_obj_t *s_language_title_label;
static lv_obj_t *s_language_value_label;
static lv_obj_t *s_temperature_rtc_option;
static lv_obj_t *s_temperature_esp_option;
static lv_obj_t *s_temperature_ds18_option;
static lv_obj_t *s_temperature_rtc_state;
static lv_obj_t *s_temperature_esp_state;
static lv_obj_t *s_temperature_ds18_state;
static lv_obj_t *s_temperature_rtc_value;
static lv_obj_t *s_temperature_esp_value;
static lv_obj_t *s_temperature_ds18_value;

static lv_obj_t *s_wifi_ap_info_label;
static lv_obj_t *s_saved_network_button_label;
static lv_obj_t *s_network_time_button_label;
static lv_obj_t *s_saved_network_overlay;
static lv_obj_t *s_saved_network_rows;
static lv_obj_t *s_saved_network_count_label;
static bool s_saved_network_rows_status_valid;
static bool s_saved_network_rows_connected;
static bool s_saved_network_rows_connecting;
static char s_saved_network_rows_connected_ssid[WIFI_MANAGER_SSID_MAX_LEN + 1];
static lv_obj_t *s_network_time_overlay;
static lv_obj_t *s_network_time_prompt_label;
static lv_obj_t *s_network_time_value_label;
static lv_obj_t *s_network_time_status_label;
static lv_obj_t *s_network_time_save_button;
static bool s_network_time_target_enabled;
static uint32_t s_last_network_time_generation_applied;

static lv_timer_t *s_refresh_timer;
static bool s_created;
static uint32_t s_refresh_stats_count;
static uint64_t s_refresh_stats_total_us;
static uint64_t s_refresh_stats_max_us;
static uint64_t s_refresh_stats_wifi_us;
static uint64_t s_refresh_stats_rtc_us;
static uint64_t s_refresh_stats_network_time_us;
static uint64_t s_refresh_stats_temperature_us;
static uint64_t s_refresh_stats_page_us;

static void config_close_saved_network_popup(void);
static void config_close_network_time_popup(void);
static void config_update_network_time_popup(void);
static void config_refresh_saved_network_count(void);
static void config_apply_footer_switch_colors(void);

void top_panel_config_set_theme_mode(ui_theme_mode_t mode)
{
    if (mode != UI_THEME_MODE_LIGHT && mode != UI_THEME_MODE_DARK) return;
    const bool dark = mode == UI_THEME_MODE_DARK;
    ui_theme_set_mode(mode);
    if (s_theme_switch != NULL) {
        if (dark) lv_obj_add_state(s_theme_switch, LV_STATE_CHECKED);
        else lv_obj_clear_state(s_theme_switch, LV_STATE_CHECKED);
    }
    config_apply_footer_switch_colors();
    status_bar_set_theme(dark);
    if (s_theme_value_label != NULL)
        lv_label_set_text(s_theme_value_label,
            ui_language_translate_text(dark ? "Dark" : "Light"));
}

bool top_panel_config_set_language(ui_language_t language)
{
    if (language != UI_LANGUAGE_ENGLISH && language != UI_LANGUAGE_INDONESIAN)
        return false;
    const bool persisted = ui_language_set(language);
    if (s_language_switch != NULL) {
        if (language == UI_LANGUAGE_INDONESIAN)
            lv_obj_add_state(s_language_switch, LV_STATE_CHECKED);
        else
            lv_obj_clear_state(s_language_switch, LV_STATE_CHECKED);
    }
    if (s_language_title_label != NULL)
        lv_label_set_text(s_language_title_label,
            language == UI_LANGUAGE_INDONESIAN ? "Bahasa" : "Language");
    if (s_language_value_label != NULL)
        lv_label_set_text(s_language_value_label,
            language == UI_LANGUAGE_INDONESIAN ? "Bahasa Indonesia" : "English");
    config_apply_footer_switch_colors();
    return persisted;
}

static void config_label_set_text_if_changed(lv_obj_t *label, const char *text)
{
    if (label == NULL) {
        return;
    }

    const char *current = lv_label_get_text(label);
    const char *raw_text = text != NULL ? text : "";
    const char *next = ui_language_is_dynamic_label(label)
        ? raw_text : ui_language_translate_label_text(label, raw_text);
    if (current == NULL || strcmp(current, next) != 0) {
        lv_label_set_text(label, next);
    }
}

static void config_label_set_localized_text_if_changed(lv_obj_t *label,
                                                        const char *text)
{
    if (label == NULL) return;

    const char *current = lv_label_get_text(label);
    const char *next = ui_language_translate_label_text(label,
                                                        text != NULL ? text : "");
    if (current == NULL || strcmp(current, next) != 0) {
        lv_label_set_text(label, next);
    }
}

static bool config_page_is_visible(lv_obj_t *page)
{
    if (page == NULL || lv_obj_is_hidden(page)) {
        return false;
    }

    lv_obj_t *panel = lv_obj_get_parent(page);
    return panel != NULL && !lv_obj_is_hidden(panel);
}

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
    lv_obj_set_style_bg_color(button, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(button, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(button, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(button, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(button, 4, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(button, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_shadow_offset_y(button, 2, LV_PART_MAIN);
    lv_obj_set_style_text_color(button, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
}

static lv_obj_t *config_create_text_button(lv_obj_t *parent,
                                            int32_t x,
                                            int32_t y,
                                            int32_t width,
                                            int32_t height,
                                            const char *text,
                                            lv_event_cb_t callback,
                                            void *user_data,
                                            uint32_t semantic_color)
{
    lv_obj_t *button = ui_button_create_cancelable(parent);
    if (button == NULL) return NULL;

    lv_obj_set_size(button, width, height);
    lv_obj_set_pos(button, x, y);
    if (semantic_color != 0U) {
        ui_button_set_semantic_color(button, semantic_color);
    } else {
        config_style_button(button);
    }

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, UI_FONT_REGULAR(10), LV_PART_MAIN);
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
    if (page != CONFIG_PAGE_WIFI) {
        config_close_saved_network_popup();
        config_close_network_time_popup();
    }

    lv_obj_set_hidden(s_main_page, page != CONFIG_PAGE_MAIN);
    lv_obj_set_hidden(s_wifi_page, page != CONFIG_PAGE_WIFI);
    lv_obj_set_hidden(s_web_server_page, page != CONFIG_PAGE_WEB_SERVER);
    lv_obj_set_hidden(s_rtc_page, page != CONFIG_PAGE_RTC);
    lv_obj_set_hidden(s_temperature_page, page != CONFIG_PAGE_TEMPERATURE);

    /* Hidden sub-pages are skipped by the global walker. Refresh after
     * revealing this page so its controls inherit the current palette. */
    ui_theme_refresh();
    top_panel_config_refresh();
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

static void config_language_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED ||
        s_language_switch == NULL) {
        return;
    }

    const ui_language_t language =
        lv_obj_has_state(s_language_switch, LV_STATE_CHECKED)
            ? UI_LANGUAGE_INDONESIAN : UI_LANGUAGE_ENGLISH;
    (void)top_panel_config_set_language(language);
}

static void config_theme_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED) {
        return;
    }

    const bool dark = lv_obj_has_state(s_theme_switch, LV_STATE_CHECKED);
    top_panel_config_set_theme_mode(
        dark ? UI_THEME_MODE_DARK : UI_THEME_MODE_LIGHT);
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
    lv_obj_t *row = ui_button_create_cancelable(parent);
    lv_obj_set_size(row, CONFIG_MENU_ROW_WIDTH, CONFIG_MENU_ROW_HEIGHT);
    lv_obj_set_pos(row, CONFIG_MENU_ROW_X, y);
    config_style_button(row);
    lv_obj_set_style_radius(row, 6, LV_PART_MAIN);

    lv_obj_t *icon = lv_label_create(row);
    lv_label_set_text(icon, symbol);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(icon,
                                disabled ? ui_theme_get_color(UI_THEME_COLOR_MUTED)
                                         : ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                LV_PART_MAIN);
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, 10, 0);

    lv_obj_t *title_label = lv_label_create(row);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_font(title_label, UI_FONT_SEMIBOLD(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(title_label,
                                lv_color_hex(disabled ? UI_COLOR_MUTED : UI_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_set_width(title_label, 145);
    lv_obj_align(title_label, LV_ALIGN_LEFT_MID, 32, 0);

    lv_obj_t *value_label = lv_label_create(row);
    lv_obj_set_width(value_label, 112);
    lv_label_set_long_mode(value_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(value_label, value != NULL ? value : "");
    lv_obj_set_style_text_font(value_label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(value_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(value_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(value_label, LV_ALIGN_RIGHT_MID, -9, 0);

    if (disabled || callback == NULL) {
        lv_obj_set_clickable(row, false);
        lv_obj_set_style_bg_color(row, ui_theme_get_color(UI_THEME_COLOR_BACKGROUND), LV_PART_MAIN);
        lv_obj_set_style_border_color(row, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
        lv_obj_set_style_shadow_width(row, 0, LV_PART_MAIN);
        lv_obj_set_style_shadow_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_text_color(row, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    } else {
        lv_obj_add_event_cb(row, callback, LV_EVENT_CLICKED, NULL);
    }

    if (value_label_out != NULL) {
        *value_label_out = value_label;
    }
    return row;
}

static void config_apply_footer_switch_colors(void)
{
    const bool light = ui_theme_get_mode() == UI_THEME_MODE_LIGHT;
    const lv_color_t off_color = light ? ui_theme_get_color(UI_THEME_COLOR_MUTED)
                                       : lv_color_hex(0x64748B);
    const lv_color_t checked_color = ui_theme_get_color(UI_THEME_COLOR_ACCENT);
    const lv_color_t knob_color = ui_theme_get_color(UI_THEME_COLOR_PANEL);

    if (s_language_switch != NULL) {
        lv_obj_set_style_bg_color(s_language_switch, off_color, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(s_language_switch, knob_color, LV_PART_KNOB);
    }
    if (s_theme_switch != NULL) {
        lv_obj_set_style_bg_color(s_theme_switch, off_color, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(s_theme_switch, checked_color,
                                  LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(s_theme_switch, knob_color, LV_PART_KNOB);
    }
}

static void config_create_footer(lv_obj_t *parent)
{
    lv_obj_t *language_card = lv_obj_create(parent);
    lv_obj_set_size(language_card, 140, CONFIG_FOOTER_HEIGHT);
    lv_obj_set_pos(language_card, 12, CONFIG_FOOTER_Y);
    lv_obj_set_style_bg_color(language_card, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(language_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(language_card, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(language_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(language_card, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(language_card, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(language_card, false);

    s_language_title_label = lv_label_create(language_card);
    ui_language_mark_dynamic_label(s_language_title_label);
    lv_label_set_text(s_language_title_label,
        ui_language_get() == UI_LANGUAGE_INDONESIAN ? "Bahasa" : "Language");
    lv_obj_set_style_text_font(s_language_title_label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_language_title_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(s_language_title_label, LV_ALIGN_LEFT_MID, 2, -5);

    s_language_value_label = lv_label_create(language_card);
    ui_language_mark_dynamic_label(s_language_value_label);
    lv_label_set_text(s_language_value_label,
        ui_language_get() == UI_LANGUAGE_INDONESIAN ? "Bahasa Indonesia" : "English");
    lv_obj_set_width(s_language_value_label, 94);
    lv_label_set_long_mode(s_language_value_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_language_value_label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_language_value_label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_language_value_label, LV_ALIGN_LEFT_MID, 2, 6);

    s_language_switch = lv_switch_create(language_card);
    lv_obj_set_size(s_language_switch, 32, 18);
    lv_obj_align(s_language_switch, LV_ALIGN_RIGHT_MID, -1, 0);
    lv_obj_set_style_bg_color(s_language_switch, lv_color_hex(0x38BDF8),
                              LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_pad_all(s_language_switch, -2, LV_PART_KNOB);
    if (ui_language_get() == UI_LANGUAGE_INDONESIAN) {
        lv_obj_add_state(s_language_switch, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(s_language_switch, config_language_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *theme_card = lv_obj_create(parent);
    lv_obj_set_size(theme_card, 140, CONFIG_FOOTER_HEIGHT);
    lv_obj_set_pos(theme_card, 168, CONFIG_FOOTER_Y);
    lv_obj_set_style_bg_color(theme_card, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(theme_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(theme_card, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(theme_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(theme_card, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(theme_card, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(theme_card, false);

    lv_obj_t *theme_title = lv_label_create(theme_card);
    lv_label_set_text(theme_title, "Theme");
    lv_obj_set_style_text_font(theme_title, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(theme_title, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(theme_title, LV_ALIGN_LEFT_MID, 2, -5);

    s_theme_value_label = lv_label_create(theme_card);
    lv_label_set_text(s_theme_value_label,
                      ui_theme_get_mode() == UI_THEME_MODE_DARK ? "Dark" : "Light");
    lv_obj_set_style_text_font(s_theme_value_label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_theme_value_label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_theme_value_label, LV_ALIGN_LEFT_MID, 2, 6);

    s_theme_switch = lv_switch_create(theme_card);
    lv_obj_set_size(s_theme_switch, 34, 19);
    lv_obj_align(s_theme_switch, LV_ALIGN_RIGHT_MID, -2, 0);
    lv_obj_set_style_pad_all(s_theme_switch, -2, LV_PART_KNOB);
    if (ui_theme_get_mode() == UI_THEME_MODE_DARK) {
        lv_obj_add_state(s_theme_switch, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(s_theme_switch, config_theme_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);

    config_apply_footer_switch_colors();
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
                                              lv_obj_t **state_label_out,
                                              lv_obj_t **temperature_label_out)
{
    lv_obj_t *button = ui_button_create_cancelable(parent);
    lv_obj_set_size(button, 292, 44);
    lv_obj_set_pos(button, 14, y);
    config_style_button(button);

    lv_obj_t *title_label = lv_label_create(button);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_font(title_label, UI_FONT_SEMIBOLD(12), LV_PART_MAIN);
    lv_obj_set_style_text_color(title_label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(title_label, LV_ALIGN_TOP_LEFT, 10, 4);

    lv_obj_t *description_label = lv_label_create(button);
    lv_label_set_text(description_label, description);
    lv_obj_set_style_text_font(description_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(description_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(description_label, LV_ALIGN_BOTTOM_LEFT, 10, -4);

    lv_obj_t *state_label = lv_label_create(button);
    lv_obj_set_width(state_label, 76);
    lv_label_set_text(state_label, "");
    lv_obj_set_style_text_font(state_label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(state_label, ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_text_align(state_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(state_label, LV_ALIGN_RIGHT_MID, -9, -7);

    lv_obj_t *temperature_label = lv_label_create(button);
    lv_obj_set_width(temperature_label, 76);
    lv_label_set_text(temperature_label, "--.-°C");
    lv_obj_set_style_text_font(temperature_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(temperature_label,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(temperature_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(temperature_label, LV_ALIGN_RIGHT_MID, -9, 8);

    lv_obj_add_event_cb(button, config_temperature_select_event_cb,
                        LV_EVENT_CLICKED, (void *)(intptr_t)source);

    if (button_out != NULL) {
        *button_out = button;
    }
    if (state_label_out != NULL) {
        *state_label_out = state_label;
    }
    if (temperature_label_out != NULL) {
        *temperature_label_out = temperature_label;
    }
}

static void config_create_temperature_page(lv_obj_t *parent)
{
    s_temperature_page = lv_obj_create(parent);
    config_page_style(s_temperature_page);

    config_create_text_button(s_temperature_page, 8, 4, 56, 24,
                              LV_SYMBOL_LEFT " BACK",
                              config_temperature_back_event_cb, NULL, false);

    s_temperature_title_label = lv_label_create(s_temperature_page);
    lv_label_set_text(s_temperature_title_label,
                      ui_language_translate_text("TEMPERATURE SOURCE"));
    ui_language_mark_dynamic_label(s_temperature_title_label);
    lv_obj_set_width(s_temperature_title_label, lv_pct(100));
    lv_obj_set_style_text_align(s_temperature_title_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_temperature_title_label, UI_FONT_SEMIBOLD(12), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_temperature_title_label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_temperature_title_label, LV_ALIGN_TOP_MID, 0, 8);

    config_create_temperature_option(s_temperature_page, 35,
                                    "DS3231 RTC", "TEMPERATURE FROM THE EXTERNAL RTC",
                                    TOP_PANEL_TEMPERATURE_RTC_DS3231,
                                    &s_temperature_rtc_option,
                                    &s_temperature_rtc_state,
                                    &s_temperature_rtc_value);

    config_create_temperature_option(s_temperature_page, 85,
                                    "ESP32-S3", "INTERNAL SILICON / DIE TEMPERATURE",
                                    TOP_PANEL_TEMPERATURE_ESP32_S3,
                                    &s_temperature_esp_option,
                                    &s_temperature_esp_state,
                                    &s_temperature_esp_value);

    config_create_temperature_option(s_temperature_page, 135,
                                    "DS18B20", "EXTERNAL 1-WIRE TEMPERATURE SENSOR",
                                    TOP_PANEL_TEMPERATURE_DS18B20,
                                    &s_temperature_ds18_option,
                                    &s_temperature_ds18_state,
                                    &s_temperature_ds18_value);

    lv_obj_t *note = lv_label_create(s_temperature_page);
    lv_label_set_text(note, "TAP A SOURCE TO USE IT IN THE STATUS BAR.");
    lv_obj_set_width(note, lv_pct(100));
    lv_obj_set_style_text_font(note, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(note, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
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
    ui_language_mark_dynamic_label(s_rtc_value_label);

    (void)config_create_menu_row(s_main_page, 1, LV_SYMBOL_WIFI,
                                 "Connect to Wi-Fi", "Not connected",
                                 config_open_wifi_event_cb, false,
                                 &s_wifi_value_label);
    ui_language_mark_dynamic_label(s_wifi_value_label);

    (void)config_create_menu_row(s_main_page, 2, LV_SYMBOL_GPS,
                                 "Web server", "Backend pending",
                                 config_open_web_server_event_cb, false,
                                 NULL);
    (void)config_create_menu_row(s_main_page, 3, LV_SYMBOL_CHARGE,
                                 "Temperature sensor", "DS3231",
                                 config_open_temperature_event_cb, false,
                                 &s_temperature_value_label);
    ui_language_mark_dynamic_label(s_temperature_value_label);

    (void)config_create_menu_row(s_main_page, 4, LV_SYMBOL_BLUETOOTH,
                                 "Bluetooth", "BT undeveloped yet",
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
        config_label_set_localized_text_if_changed(s_web_server_ssid_label, "Wi-Fi status unavailable");
        config_label_set_localized_text_if_changed(s_web_server_ip_label, "IP address unavailable");
    } else {
        if (wifi_connected && wifi_status.ssid[0] != '\0') {
            config_label_set_text_if_changed(s_web_server_ssid_label, wifi_status.ssid);
        } else if (wifi_status.state == WIFI_MANAGER_STATE_CONNECTING ||
                   wifi_status.state == WIFI_MANAGER_STATE_OBTAINING_IP) {
            config_label_set_localized_text_if_changed(s_web_server_ssid_label, "Connecting to Wi-Fi...");
        } else if (wifi_status.state == WIFI_MANAGER_STATE_DISABLED) {
            config_label_set_localized_text_if_changed(s_web_server_ssid_label, "Wi-Fi disabled");
        } else {
            config_label_set_localized_text_if_changed(s_web_server_ssid_label, "Not connected");
        }

        if (wifi_connected && wifi_status.ip_address[0] != '\0') {
            config_label_set_text_if_changed(s_web_server_ip_label, wifi_status.ip_address);
        } else if (wifi_status.state == WIFI_MANAGER_STATE_CONNECTING ||
                   wifi_status.state == WIFI_MANAGER_STATE_OBTAINING_IP) {
            config_label_set_localized_text_if_changed(s_web_server_ip_label, "Waiting for IP address...");
        } else {
            config_label_set_localized_text_if_changed(s_web_server_ip_label, "Connect Wi-Fi to obtain an IP");
        }
    }

    web_server_status_t server_status = {0};
    const esp_err_t server_error = web_server_get_status(&server_status);
    const char *server_text = "STARTING...";
    lv_color_t server_color = lv_color_hex(UI_COLOR_ORANGE);

    if (server_error == ESP_OK) {
        switch (server_status.state) {
        case WEB_SERVER_STATE_RUNNING:
            server_text = "HTTP LISTENING";
            server_color = lv_color_hex(0x00C853);
            break;
        case WEB_SERVER_STATE_WAITING_FOR_WIFI:
            server_text = "WAITING FOR WI-FI";
            server_color = lv_color_hex(UI_COLOR_ORANGE);
            break;
        case WEB_SERVER_STATE_STOPPED:
            server_text = "SERVER STOPPED";
            server_color = ui_theme_get_color(UI_THEME_COLOR_MUTED);
            break;
        case WEB_SERVER_STATE_ERROR:
            server_text = "SERVER ERROR";
            server_color = lv_color_hex(0xFF3333);
            break;
        case WEB_SERVER_STATE_DISABLED:
        default:
            server_text = "SERVER DISABLED";
            server_color = ui_theme_get_color(UI_THEME_COLOR_MUTED);
            break;
        }

        char port_text[8];
        (void)snprintf(port_text, sizeof(port_text), "%u",
                       (unsigned)server_status.port);
        config_label_set_text_if_changed(s_web_server_port_label, port_text);

        if (server_status.state == WEB_SERVER_STATE_DISABLED) {
            config_label_set_text_if_changed(s_web_server_output_label, "GPIO 16: N/A");
            lv_obj_set_style_text_color(s_web_server_output_label,
                                        ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                        LV_PART_MAIN);
        } else {
            char output_text[32];
            (void)snprintf(output_text, sizeof(output_text), "GPIO %d: %s",
                           server_status.gpio_num,
                           server_status.output_on ? "ON" : "OFF");
            config_label_set_text_if_changed(s_web_server_output_label, output_text);
            lv_obj_set_style_text_color(
                s_web_server_output_label,
                server_status.output_on ? lv_color_hex(0x00C853)
                                        : ui_theme_get_color(UI_THEME_COLOR_MUTED),
                LV_PART_MAIN);
        }
    } else {
        config_label_set_text_if_changed(s_web_server_port_label, "--");
        config_label_set_text_if_changed(s_web_server_output_label, "GPIO 16: --");
        lv_obj_set_style_text_color(s_web_server_output_label,
                                    ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                    LV_PART_MAIN);
    }

    config_label_set_text_if_changed(s_web_server_status_label, server_text);
    lv_obj_set_style_text_color(s_web_server_status_label,
                                server_color, LV_PART_MAIN);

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
        config_label_set_text_if_changed(s_web_server_note_label, url_text);
    } else if (server_error == ESP_OK &&
               server_status.state == WEB_SERVER_STATE_WAITING_FOR_WIFI) {
        config_label_set_text_if_changed(
            s_web_server_note_label,
            "CONNECT WI-FI --- HTTP AUTO-STARTS AFTER DHCP");
    } else if (server_error == ESP_OK &&
               server_status.state == WEB_SERVER_STATE_STOPPED) {
        config_label_set_text_if_changed(
            s_web_server_note_label,
            "SERVER STOPPED --- RESTART VIA API");
    } else {
        config_label_set_text_if_changed(
            s_web_server_note_label,
            "HTTP CONTROLS ARE AVAILABLE ON THE LOCAL WI-FI");
    }
}

static void config_create_web_server_page(lv_obj_t *parent)
{
    s_web_server_page = lv_obj_create(parent);
    config_page_style(s_web_server_page);

    config_create_text_button(s_web_server_page, 8, 4, 56, 24,
                              LV_SYMBOL_LEFT " BACK",
                              config_web_server_back_event_cb, NULL, false);

    lv_obj_t *title = lv_label_create(s_web_server_page);
    lv_label_set_text(title, "WEB SERVER");
    lv_obj_set_width(title, lv_pct(100));
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_font(title, UI_FONT_SEMIBOLD(12), LV_PART_MAIN);
    lv_obj_set_style_text_color(title, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    lv_obj_t *service_card = lv_obj_create(s_web_server_page);
    lv_obj_set_size(service_card, 292, 44);
    lv_obj_set_pos(service_card, 14, 42);
    lv_obj_set_style_bg_color(service_card, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(service_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(service_card, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(service_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(service_card, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(service_card, 6, LV_PART_MAIN);
    lv_obj_set_scrollable(service_card, false);

    lv_obj_t *service_title = lv_label_create(service_card);
    lv_label_set_text(service_title, "SERVER STATUS");
    lv_obj_set_style_text_font(service_title, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(service_title, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(service_title, LV_ALIGN_TOP_LEFT, 2, 0);

    s_web_server_status_label = lv_label_create(service_card);
    lv_label_set_text(s_web_server_status_label, "STARTING...");
    lv_obj_set_style_text_font(s_web_server_status_label, UI_FONT_SEMIBOLD(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_status_label, lv_color_hex(UI_COLOR_ORANGE), LV_PART_MAIN);
    lv_obj_align(s_web_server_status_label, LV_ALIGN_TOP_RIGHT, -2, 0);

    lv_obj_t *service_note = lv_label_create(service_card);
    lv_label_set_text(service_note, "AUTO-STARTS WHEN WI-FI RECEIVES AN IP");
    lv_obj_set_style_text_font(service_note, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(service_note, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(service_note, LV_ALIGN_BOTTOM_LEFT, 2, -1);

    lv_obj_t *network_card = lv_obj_create(s_web_server_page);
    lv_obj_set_size(network_card, 292, 58);
    lv_obj_set_pos(network_card, 14, 94);
    lv_obj_set_style_bg_color(network_card, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(network_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(network_card, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(network_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(network_card, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(network_card, 6, LV_PART_MAIN);
    lv_obj_set_scrollable(network_card, false);

    lv_obj_t *network_title = lv_label_create(network_card);
    lv_label_set_text(network_title, "WI-FI NETWORK");
    lv_obj_set_style_text_font(network_title, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(network_title, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(network_title, LV_ALIGN_TOP_LEFT, 2, 0);

    s_web_server_ssid_label = lv_label_create(network_card);
    ui_language_mark_dynamic_label(s_web_server_ssid_label);
    lv_obj_set_width(s_web_server_ssid_label, 270);
    lv_label_set_long_mode(s_web_server_ssid_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_web_server_ssid_label, "Not connected");
    lv_obj_set_style_text_font(s_web_server_ssid_label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_ssid_label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_web_server_ssid_label, LV_ALIGN_TOP_LEFT, 2, 14);

    s_web_server_ip_label = lv_label_create(network_card);
    ui_language_mark_dynamic_label(s_web_server_ip_label);
    lv_obj_set_width(s_web_server_ip_label, 270);
    lv_label_set_long_mode(s_web_server_ip_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_web_server_ip_label, "Connect Wi-Fi to obtain an IP");
    lv_obj_set_style_text_font(s_web_server_ip_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_ip_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(s_web_server_ip_label, LV_ALIGN_BOTTOM_LEFT, 2, 0);

    lv_obj_t *port_card = lv_obj_create(s_web_server_page);
    lv_obj_set_size(port_card, 140, 34);
    lv_obj_set_pos(port_card, 14, 160);
    lv_obj_set_style_bg_color(port_card, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(port_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(port_card, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(port_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(port_card, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(port_card, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(port_card, false);

    lv_obj_t *port_title = lv_label_create(port_card);
    lv_label_set_text(port_title, "HTTP PORT");
    lv_obj_set_style_text_font(port_title, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(port_title, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(port_title, LV_ALIGN_TOP_LEFT, 1, 0);

    s_web_server_port_label = lv_label_create(port_card);
    ui_language_mark_dynamic_label(s_web_server_port_label);
    lv_label_set_text(s_web_server_port_label, "80");
    lv_obj_set_style_text_font(s_web_server_port_label, UI_FONT_REGULAR(12), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_port_label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_web_server_port_label, LV_ALIGN_RIGHT_MID, -3, 0);

    lv_obj_t *control_card = lv_obj_create(s_web_server_page);
    lv_obj_set_size(control_card, 140, 34);
    lv_obj_set_pos(control_card, 166, 160);
    lv_obj_set_style_bg_color(control_card, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(control_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(control_card, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(control_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(control_card, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(control_card, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(control_card, false);

    lv_obj_t *control_title = lv_label_create(control_card);
    lv_label_set_text(control_title, "BOARD OUTPUT");
    lv_obj_set_style_text_font(control_title, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(control_title, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(control_title, LV_ALIGN_TOP_LEFT, 1, 0);

    s_web_server_output_label = lv_label_create(control_card);
    ui_language_mark_dynamic_label(s_web_server_output_label);
    lv_label_set_text(s_web_server_output_label, "GPIO 16: OFF");
    lv_obj_set_style_text_font(s_web_server_output_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_output_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(s_web_server_output_label, LV_ALIGN_RIGHT_MID, -3, 0);

    s_web_server_note_label = lv_label_create(s_web_server_page);
    lv_label_set_text(s_web_server_note_label, "CONNECT WI-FI — HTTP AUTO-STARTS AFTER DHCP");
    lv_obj_set_width(s_web_server_note_label, 302);
    lv_label_set_long_mode(s_web_server_note_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_web_server_note_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_web_server_note_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_web_server_note_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(s_web_server_note_label, LV_ALIGN_BOTTOM_MID, 0, -2);

    lv_obj_set_hidden(s_web_server_page, true);
}

static lv_obj_t *config_create_modal_overlay(lv_obj_t **overlay_out,
                                                   int32_t dialog_width,
                                                   int32_t dialog_height)
{
    lv_display_t *display = lv_display_get_default();
    if (display == NULL || overlay_out == NULL) return NULL;

    lv_obj_t *top_layer = lv_display_get_layer_top(display);
    lv_obj_t *overlay = lv_obj_create(top_layer);
    lv_obj_set_size(overlay,
                    lv_display_get_horizontal_resolution(display),
                    lv_display_get_vertical_resolution(display));
    lv_obj_set_pos(overlay, 0, 0);
    lv_obj_set_style_bg_color(overlay, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_50, LV_PART_MAIN);
    lv_obj_set_style_border_width(overlay, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(overlay, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(overlay, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(overlay, false);
    lv_obj_set_clickable(overlay, true);

    lv_obj_t *dialog = lv_obj_create(overlay);
    lv_obj_set_size(dialog, dialog_width, dialog_height);
    lv_obj_center(dialog);
    lv_obj_set_style_bg_color(dialog, ui_theme_get_color(UI_THEME_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(dialog, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(dialog, ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_border_width(dialog, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(dialog, 10, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(dialog, 12, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(dialog, LV_OPA_40, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dialog, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(dialog, false);
    lv_obj_set_clickable(dialog, true);

    *overlay_out = overlay;
    return dialog;
}

static void config_popup_overlay_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        lv_event_get_target_obj(event) != lv_event_get_current_target_obj(event)) {
        return;
    }

    if (lv_event_get_user_data(event) == (void *)(intptr_t)1) {
        config_close_saved_network_popup();
    } else {
        config_close_network_time_popup();
    }
}

static void config_close_saved_network_popup(void)
{
    if (s_saved_network_overlay != NULL) {
        lv_obj_delete(s_saved_network_overlay);
        s_saved_network_overlay = NULL;
    }
    s_saved_network_rows = NULL;
    s_saved_network_count_label = NULL;
    s_saved_network_rows_status_valid = false;
    s_saved_network_rows_connected = false;
    s_saved_network_rows_connecting = false;
    s_saved_network_rows_connected_ssid[0] = '\0';
}

static void config_close_network_time_popup(void)
{
    if (s_network_time_overlay != NULL) {
        lv_obj_delete(s_network_time_overlay);
        s_network_time_overlay = NULL;
    }
    s_network_time_prompt_label = NULL;
    s_network_time_value_label = NULL;
    s_network_time_status_label = NULL;
    s_network_time_save_button = NULL;
}

static void config_saved_networks_refresh_rows(void);

static void config_saved_network_connect_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;

    const size_t index = (size_t)(intptr_t)lv_event_get_user_data(event);
    wifi_manager_saved_network_t networks[WIFI_MANAGER_SAVED_NETWORK_LIMIT] = {0};
    size_t count = 0U;
    wifi_manager_status_t status = {0};

    const esp_err_t list_error = wifi_manager_get_saved_networks(
        networks, WIFI_MANAGER_SAVED_NETWORK_LIMIT, &count);
    if (list_error != ESP_OK || index >= count) {
        simple_ui_set_wifi_status("Saved network is no longer available.",
                                  SIMPLE_UI_WIFI_ERROR);
        config_saved_networks_refresh_rows();
        return;
    }

    (void)wifi_manager_get_status(&status);
    const bool station_busy =
        status.state == WIFI_MANAGER_STATE_CONNECTED ||
        status.state == WIFI_MANAGER_STATE_CONNECTING ||
        status.state == WIFI_MANAGER_STATE_OBTAINING_IP;
    const bool disconnect_current =
        station_busy && strcmp(status.ssid, networks[index].ssid) == 0;

    const esp_err_t error = disconnect_current
        ? wifi_manager_disconnect()
        : wifi_manager_connect_saved(index);

    if (error == ESP_OK && disconnect_current) {
        simple_ui_set_wifi_status("Disconnecting from saved network...",
                                  SIMPLE_UI_WIFI_BUSY);
        /* Keep the popup open; the 1-second UI refresh changes the row back
         * to CONNECT after the station-disconnected event updates the state.
         * Avoid deleting the currently pressed button from its own callback. */
        return;
    } else if (error == ESP_OK) {
        simple_ui_set_wifi_status("Connecting to saved network...",
                                  SIMPLE_UI_WIFI_BUSY);
        config_close_saved_network_popup();
    } else if (error == ESP_ERR_INVALID_STATE) {
        simple_ui_set_wifi_status("A Wi-Fi connection is already in progress.",
                                  SIMPLE_UI_WIFI_BUSY);
    } else {
        simple_ui_set_wifi_status(disconnect_current
                                      ? "Could not disconnect from Wi-Fi."
                                      : "Could not connect to the saved network.",
                                  SIMPLE_UI_WIFI_ERROR);
    }
    top_panel_config_refresh();
}

static void config_saved_network_remove_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;

    const size_t index = (size_t)(intptr_t)lv_event_get_user_data(event);
    const esp_err_t error = wifi_manager_remove_saved_network(index);
    if (error == ESP_OK) {
        config_saved_networks_refresh_rows();
        config_refresh_saved_network_count();
    } else {
        ESP_LOGW("top_panel", "Could not forget saved Wi-Fi network: %s",
                 esp_err_to_name(error));
    }
}

static void config_saved_networks_refresh_rows(void)
{
    if (s_saved_network_rows == NULL) return;

    lv_obj_t *child = lv_obj_get_child(s_saved_network_rows, 0);
    while (child != NULL) {
        lv_obj_delete(child);
        child = lv_obj_get_child(s_saved_network_rows, 0);
    }

    wifi_manager_saved_network_t networks[WIFI_MANAGER_SAVED_NETWORK_LIMIT] = {0};
    size_t count = 0U;
    const esp_err_t error = wifi_manager_get_saved_networks(
        networks, WIFI_MANAGER_SAVED_NETWORK_LIMIT, &count);
    if (error != ESP_OK) count = 0U;

    wifi_manager_status_t wifi_status = {0};
    const bool status_valid = wifi_manager_get_status(&wifi_status) == ESP_OK;
    const bool connected = status_valid &&
        wifi_status.state == WIFI_MANAGER_STATE_CONNECTED;
    const bool connecting = status_valid &&
        (wifi_status.state == WIFI_MANAGER_STATE_CONNECTING ||
         wifi_status.state == WIFI_MANAGER_STATE_OBTAINING_IP);
    const char *active_ssid =
        (connected || connecting) ? wifi_status.ssid : "";
    s_saved_network_rows_status_valid = true;
    s_saved_network_rows_connected = connected;
    s_saved_network_rows_connecting = connecting;
    (void)strlcpy(s_saved_network_rows_connected_ssid,
                  active_ssid,
                  sizeof(s_saved_network_rows_connected_ssid));

    if (s_saved_network_count_label != NULL) {
        char count_text[24];
        (void)snprintf(count_text, sizeof(count_text), "%u %s",
                       (unsigned)count,
                       ui_language_get() == UI_LANGUAGE_INDONESIAN
                           ? "TERSIMPAN" : "SAVED");
        lv_label_set_text(s_saved_network_count_label, count_text);
    }

    if (count == 0U) {
        lv_obj_t *empty = lv_label_create(s_saved_network_rows);
        lv_label_set_text(empty, "No saved networks yet.");
        lv_obj_set_style_text_font(empty, UI_FONT_REGULAR(10), LV_PART_MAIN);
        lv_obj_set_style_text_color(empty, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
        lv_obj_center(empty);
        return;
    }

    for (size_t i = 0; i < count; ++i) {
        lv_obj_t *row = lv_obj_create(s_saved_network_rows);
        lv_obj_set_size(row, CONFIG_SAVED_NETWORK_ROW_WIDTH,
                        CONFIG_SAVED_NETWORK_ROW_HEIGHT);
        lv_obj_set_pos(row, 0, (int32_t)i *
                              (CONFIG_SAVED_NETWORK_ROW_HEIGHT +
                               CONFIG_SAVED_NETWORK_ROW_GAP));
        lv_obj_set_style_bg_color(row, ui_theme_get_color(UI_THEME_COLOR_CARD), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(row, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
        lv_obj_set_style_border_width(row, 1, LV_PART_MAIN);
        lv_obj_set_style_radius(row, 6, LV_PART_MAIN);
        lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
        lv_obj_set_scrollable(row, false);

        const bool network_is_selected =
            (connected || connecting) &&
            strcmp(networks[i].ssid, active_ssid) == 0;
        const char *connect_text =
            network_is_selected ? "DISCONNECT" : "CONNECT";

        /* Size the action button from its actual label so DISCONNECT gets
         * more room than CONNECT without colliding with the remove button. */
        lv_point_t connect_text_size = {0};
        lv_text_get_size(&connect_text_size, connect_text,
                         UI_FONT_MEDIUM(10), 0, 0, LV_COORD_MAX,
                         LV_TEXT_FLAG_NONE);
        const int32_t measured_connect_width =
            connect_text_size.x + CONFIG_SAVED_NETWORK_BUTTON_TEXT_PAD;
        const int32_t connect_width =
            measured_connect_width > CONFIG_SAVED_NETWORK_CONNECT_MIN_WIDTH
                ? measured_connect_width
                : CONFIG_SAVED_NETWORK_CONNECT_MIN_WIDTH;
        const int32_t connect_x =
            CONFIG_SAVED_NETWORK_REMOVE_X -
            CONFIG_SAVED_NETWORK_ROW_CONTROL_GAP - connect_width;
        const int32_t ssid_width =
            connect_x - CONFIG_SAVED_NETWORK_ROW_PADDING_X - 4;

        lv_obj_t *ssid = lv_label_create(row);
        ui_language_mark_dynamic_label(ssid);
        lv_obj_set_width(ssid, ssid_width);
        lv_label_set_long_mode(ssid, LV_LABEL_LONG_MODE_DOTS);
        lv_label_set_text(ssid, networks[i].ssid);
        lv_obj_set_style_text_font(ssid, UI_FONT_REGULAR(10), LV_PART_MAIN);
        lv_obj_set_style_text_color(ssid, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
        lv_obj_align(ssid, LV_ALIGN_LEFT_MID,
                     CONFIG_SAVED_NETWORK_ROW_PADDING_X, 0);

        lv_obj_t *connect = config_create_text_button(
            row, connect_x, CONFIG_SAVED_NETWORK_ROW_PADDING_Y,
            connect_width, CONFIG_SAVED_NETWORK_BUTTON_HEIGHT,
            connect_text, config_saved_network_connect_event_cb,
            (void *)(intptr_t)i, false);
        lv_obj_set_style_text_color(
            connect,
            network_is_selected ? lv_color_hex(UI_COLOR_RED)
                                : ui_theme_get_color(UI_THEME_COLOR_GREEN),
            LV_PART_MAIN);
        lv_obj_set_style_shadow_opa(connect, LV_OPA_TRANSP, LV_PART_MAIN);

        lv_obj_t *remove = config_create_text_button(
            row, CONFIG_SAVED_NETWORK_REMOVE_X,
            CONFIG_SAVED_NETWORK_ROW_PADDING_Y,
            CONFIG_SAVED_NETWORK_REMOVE_WIDTH,
            CONFIG_SAVED_NETWORK_BUTTON_HEIGHT, LV_SYMBOL_TRASH,
            config_saved_network_remove_event_cb, (void *)(intptr_t)i, false);
        lv_obj_set_style_text_color(remove, lv_color_hex(UI_COLOR_RED), LV_PART_MAIN);
        lv_obj_set_style_shadow_opa(remove, LV_OPA_TRANSP, LV_PART_MAIN);
    }
}

static void config_saved_network_close_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        config_close_saved_network_popup();
    }
}

static void config_saved_networks_open_event_cb(lv_event_t *event)
{
    (void)event;
    if (s_saved_network_overlay != NULL) return;

    lv_obj_t *dialog = config_create_modal_overlay(
        &s_saved_network_overlay, 306, 226);
    if (dialog == NULL) {
        config_close_saved_network_popup();
        return;
    }
    lv_obj_add_event_cb(s_saved_network_overlay, config_popup_overlay_event_cb,
                        LV_EVENT_CLICKED, (void *)(intptr_t)1);

    lv_obj_t *title = lv_label_create(dialog);
    lv_label_set_text(title, "SAVED NETWORKS");
    lv_obj_set_style_text_font(title, UI_FONT_SEMIBOLD(12), LV_PART_MAIN);
    lv_obj_set_style_text_color(title, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 10, 8);

    s_saved_network_count_label = lv_label_create(dialog);
    ui_language_mark_dynamic_label(s_saved_network_count_label);
    lv_label_set_text(s_saved_network_count_label, "0 SAVED");
    lv_obj_set_style_text_font(s_saved_network_count_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_saved_network_count_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(s_saved_network_count_label, LV_ALIGN_TOP_RIGHT, -10, 12);

    s_saved_network_rows = lv_obj_create(dialog);
    lv_obj_set_size(s_saved_network_rows, 290, CONFIG_SAVED_NETWORK_LIST_HEIGHT);
    lv_obj_set_pos(s_saved_network_rows, 8, 36);
    lv_obj_set_style_bg_opa(s_saved_network_rows, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_saved_network_rows, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_saved_network_rows, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(s_saved_network_rows, true);
    lv_obj_set_scroll_dir(s_saved_network_rows, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_saved_network_rows, LV_SCROLLBAR_MODE_AUTO);

    (void)config_create_text_button(dialog, 220, 190, 76, 25,
                                    LV_SYMBOL_CLOSE " CLOSE",
                                    config_saved_network_close_event_cb, NULL,
                                    UI_COLOR_RED);
    config_saved_networks_refresh_rows();
}

static void config_network_time_cancel_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        config_close_network_time_popup();
    }
}

static void config_network_time_save_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;

    struct tm network_time = {0};
    uint32_t generation = 0U;
    if (s_network_time_target_enabled &&
        wifi_manager_get_network_time(&network_time, &generation) != ESP_OK) {
        if (s_network_time_status_label != NULL) {
            lv_label_set_text(s_network_time_status_label,
                              "NETWORK TIME IS NOT READY YET");
            lv_obj_set_style_text_color(s_network_time_status_label,
                                         lv_color_hex(UI_COLOR_RED), LV_PART_MAIN);
        }
        return;
    }

    const esp_err_t preference_error =
        wifi_manager_set_network_time_enabled(s_network_time_target_enabled);
    if (preference_error != ESP_OK) {
        if (s_network_time_status_label != NULL) {
            lv_label_set_text(s_network_time_status_label,
                              "COULD NOT SAVE NETWORK-TIME PREFERENCE");
            lv_obj_set_style_text_color(s_network_time_status_label,
                                        lv_color_hex(UI_COLOR_RED), LV_PART_MAIN);
        }
        return;
    }

    if (s_network_time_target_enabled) {
        const esp_err_t rtc_error = device_monitor_request_rtc_set_time(&network_time);
        if (rtc_error == ESP_OK) {
            s_last_network_time_generation_applied = generation;
        } else if (rtc_error != ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGW("top_panel", "Network-time preference saved; RTC update could not be queued: %s",
                     esp_err_to_name(rtc_error));
        }
    }

    config_close_network_time_popup();
    top_panel_config_refresh();
}

static void config_update_network_time_popup(void)
{
    if (s_network_time_overlay == NULL) return;

    wifi_manager_status_t wifi_status = {0};
    const bool connected =
        wifi_manager_get_status(&wifi_status) == ESP_OK &&
        wifi_status.state == WIFI_MANAGER_STATE_CONNECTED;

    if (s_network_time_prompt_label != NULL) {
        char prompt[88];
        if (!connected) {
            (void)snprintf(prompt, sizeof(prompt), "CONNECT TO WI-FI FIRST");
        } else if (s_network_time_target_enabled) {
            (void)snprintf(prompt, sizeof(prompt), "USE \"%s\" LOCAL TIME?",
                           wifi_status.ssid);
        } else {
            (void)snprintf(prompt, sizeof(prompt), "TURN OFF NETWORK TIME?");
        }
        config_label_set_localized_text_if_changed(s_network_time_prompt_label, prompt);
    }

    struct tm network_time = {0};
    uint32_t generation = 0U;
    const esp_err_t time_error =
        wifi_manager_get_network_time(&network_time, &generation);
    const bool time_available = time_error == ESP_OK;

    if (s_network_time_value_label != NULL) {
        if (time_available) {
            char time_text[24];
            if (ui_time_format_format(time_text, sizeof(time_text),
                                      &network_time, true)) {
                lv_label_set_text(s_network_time_value_label, time_text);
            }
        } else {
            lv_label_set_text(s_network_time_value_label, "WAITING FOR TIME");
        }
    }

    if (s_network_time_status_label != NULL) {
        if (time_available) {
            char date_text[32];
            (void)strftime(date_text, sizeof(date_text), "%d/%m/%Y",
                            &network_time);
            lv_label_set_text(s_network_time_status_label, date_text);
            lv_obj_set_style_text_color(s_network_time_status_label,
                                        ui_theme_get_color(UI_THEME_COLOR_GREEN), LV_PART_MAIN);
        } else {
            config_label_set_localized_text_if_changed(
                s_network_time_status_label,
                connected ? "WAITING FOR SNTP SYNC" : "STA NOT CONNECTED");
            lv_obj_set_style_text_color(s_network_time_status_label,
                                        lv_color_hex(UI_COLOR_ORANGE), LV_PART_MAIN);
        }
    }

    if (s_network_time_save_button != NULL) {
        const bool can_save = !s_network_time_target_enabled || time_available;
        if (can_save) {
            lv_obj_remove_state(s_network_time_save_button, LV_STATE_DISABLED);
        } else {
            lv_obj_add_state(s_network_time_save_button, LV_STATE_DISABLED);
        }
    }
}

static void config_network_time_open_event_cb(lv_event_t *event)
{
    (void)event;
    if (s_network_time_overlay != NULL) return;

    bool current_enabled = false;
    (void)wifi_manager_get_network_time_enabled(&current_enabled);
    s_network_time_target_enabled = !current_enabled;

    lv_obj_t *dialog = config_create_modal_overlay(
        &s_network_time_overlay, 304, 174);
    if (dialog == NULL) {
        config_close_network_time_popup();
        return;
    }
    lv_obj_add_event_cb(s_network_time_overlay, config_popup_overlay_event_cb,
                        LV_EVENT_CLICKED, (void *)(intptr_t)2);

    s_network_time_prompt_label = lv_label_create(dialog);
    lv_obj_set_width(s_network_time_prompt_label, 284);
    lv_label_set_long_mode(s_network_time_prompt_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_network_time_prompt_label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_network_time_prompt_label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_network_time_prompt_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(s_network_time_prompt_label, LV_ALIGN_TOP_MID, 0, 12);

    s_network_time_value_label = lv_label_create(dialog);
    lv_obj_set_width(s_network_time_value_label, 284);
    lv_label_set_text(s_network_time_value_label, "WAITING FOR TIME");
    lv_obj_set_style_text_font(s_network_time_value_label, UI_FONT_SEMIBOLD(16), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_network_time_value_label, ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_network_time_value_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(s_network_time_value_label, LV_ALIGN_CENTER, 0,
                 CONFIG_NETWORK_TIME_VALUE_Y_OFFSET);

    s_network_time_status_label = lv_label_create(dialog);
    lv_obj_set_width(s_network_time_status_label, 284);
    lv_label_set_text(s_network_time_status_label, "WAITING FOR SNTP SYNC");
    lv_obj_set_style_text_font(s_network_time_status_label, UI_FONT_SEMIBOLD(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_network_time_status_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(s_network_time_status_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(s_network_time_status_label, LV_ALIGN_CENTER, 0,
                 CONFIG_NETWORK_TIME_STATUS_Y_OFFSET);

    (void)config_create_text_button(dialog, 76, 138, 72, 25,
                                    LV_SYMBOL_CLOSE " CANCEL",
                                    config_network_time_cancel_event_cb, NULL,
                                    UI_COLOR_RED);
    s_network_time_save_button = config_create_text_button(
        dialog, 156, 138, 72, 25, LV_SYMBOL_OK " SAVE",
        config_network_time_save_event_cb, NULL, UI_COLOR_GREEN);
    config_update_network_time_popup();
}

static void config_refresh_saved_network_count(void)
{
    if (s_saved_network_button_label == NULL) return;

    wifi_manager_saved_network_t networks[WIFI_MANAGER_SAVED_NETWORK_LIMIT] = {0};
    size_t count = 0U;
    if (wifi_manager_get_saved_networks(networks,
                                        WIFI_MANAGER_SAVED_NETWORK_LIMIT,
                                        &count) != ESP_OK) {
        count = 0U;
    }

    char label[40];
    if (ui_language_get() == UI_LANGUAGE_INDONESIAN) {
        (void)snprintf(label, sizeof(label), "JARINGAN TERSIMPAN: %u",
                       (unsigned)count);
    } else {
        (void)snprintf(label, sizeof(label), "SAVED NETWORKS: %u",
                       (unsigned)count);
    }
    config_label_set_text_if_changed(s_saved_network_button_label, label);
}

static void config_refresh_network_time_button(void)
{
    if (s_network_time_button_label == NULL) return;

    bool enabled = false;
    const bool available =
        wifi_manager_get_network_time_enabled(&enabled) == ESP_OK;
    config_label_set_text_if_changed(
        s_network_time_button_label,
        available
            ? (enabled ? "USE NETWORK TIME: TRUE"
                       : "USE NETWORK TIME: FALSE")
            : "USE NETWORK TIME: N/A");
}

static void config_saved_networks_open_event_cb(lv_event_t *event);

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
                              config_wifi_back_event_cb, NULL, false);

    s_wifi_ap_info_label = lv_label_create(s_wifi_page);
    lv_obj_set_width(s_wifi_ap_info_label, 296);
    lv_label_set_long_mode(s_wifi_ap_info_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(s_wifi_ap_info_label, "RECOVERY AP: CHECKING...");
    lv_obj_set_style_text_font(s_wifi_ap_info_label, UI_FONT_REGULAR(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_wifi_ap_info_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_pos(s_wifi_ap_info_label, 12, 149);

    lv_obj_t *saved_button = config_create_text_button(
        s_wifi_page, 8, 177, 146, 24, "SAVED NETWORKS: 0",
        config_saved_networks_open_event_cb, NULL, false);
    s_saved_network_button_label = lv_obj_get_child(saved_button, 0);

    lv_obj_t *network_time_button = config_create_text_button(
        s_wifi_page, 162, 177, 150, 24, "USE NETWORK TIME: OFF",
        config_network_time_open_event_cb, NULL, false);
    s_network_time_button_label = lv_obj_get_child(network_time_button, 0);

    lv_obj_set_hidden(s_wifi_page, true);
}

static void config_rtc_back_cb(void *user_data)
{
    (void)user_data;
    top_panel_config_show_main();
}

static void config_network_time_open_from_rtc(void *user_data)
{
    (void)user_data;
    config_network_time_open_event_cb(NULL);
}

static void config_time_format_changed(void *user_data)
{
    (void)user_data;
    top_panel_config_refresh();
}

static void config_create_rtc_page(lv_obj_t *parent)
{
    rtc_editor_set_network_time_callback(config_network_time_open_from_rtc, NULL);
    rtc_editor_set_time_format_callback(config_time_format_changed, NULL);
    s_rtc_page = rtc_editor_create(parent, config_rtc_back_cb, NULL);
}

static void config_update_temperature_page(void)
{
    const top_panel_temperature_source_t selected =
        top_panel_temperature_source_get();
    float rtc_temperature = 0.0f;
    float esp_temperature = 0.0f;
    float ds18_temperature = 0.0f;
    bool rtc_available = false;
    bool esp_available = false;
    bool ds18_available = false;

    top_panel_temperature_source_t previous = selected;
    top_panel_temperature_source_set(TOP_PANEL_TEMPERATURE_RTC_DS3231);
    rtc_available = top_panel_temperature_read(&rtc_temperature) == ESP_OK;
    top_panel_temperature_source_set(TOP_PANEL_TEMPERATURE_ESP32_S3);
    esp_available = top_panel_temperature_read(&esp_temperature) == ESP_OK;
    top_panel_temperature_source_set(TOP_PANEL_TEMPERATURE_DS18B20);
    ds18_available = top_panel_temperature_read(&ds18_temperature) == ESP_OK;
    top_panel_temperature_source_set(previous);

    if (s_temperature_title_label != NULL) {
        const char *title =
            ui_language_translate_text("TEMPERATURE SOURCE");
        if (strcmp(lv_label_get_text(s_temperature_title_label), title) != 0) {
            lv_label_set_text(s_temperature_title_label, title);
        }
    }

    if (s_temperature_rtc_state != NULL) {
        config_label_set_localized_text_if_changed(
            s_temperature_rtc_state,
            selected == TOP_PANEL_TEMPERATURE_RTC_DS3231
                ? "Selected"
                : (rtc_available ? "Available" : "Unavailable"));
    }
    if (s_temperature_esp_state != NULL) {
        config_label_set_localized_text_if_changed(
            s_temperature_esp_state,
            selected == TOP_PANEL_TEMPERATURE_ESP32_S3
                ? "Selected"
                : (esp_available ? "Available" : "Unavailable"));
    }
    if (s_temperature_ds18_state != NULL) {
        config_label_set_localized_text_if_changed(
            s_temperature_ds18_state,
            selected == TOP_PANEL_TEMPERATURE_DS18B20
                ? "Selected"
                : (ds18_available ? "Available" : "Unavailable"));
    }

    const struct {
        lv_obj_t *label;
        bool available;
        float temperature;
    } temperature_values[] = {
        { s_temperature_rtc_value, rtc_available, rtc_temperature },
        { s_temperature_esp_value, esp_available, esp_temperature },
        { s_temperature_ds18_value, ds18_available, ds18_temperature },
    };
    for (size_t i = 0; i < (sizeof(temperature_values) / sizeof(temperature_values[0])); ++i) {
        lv_obj_t *label = temperature_values[i].label;
        if (label == NULL) {
            continue;
        }

        char value[20];
        if (temperature_values[i].available) {
            (void)snprintf(value, sizeof(value), "%.1f°C",
                           (double)temperature_values[i].temperature);
        } else {
            (void)snprintf(value, sizeof(value), "--.-°C");
        }
        config_label_set_text_if_changed(label, value);
        lv_obj_set_style_text_color(
            label,
            ui_theme_get_color(temperature_values[i].available
                                   ? UI_THEME_COLOR_GREEN
                                   : UI_THEME_COLOR_MUTED),
            LV_PART_MAIN);
    }

    if (s_temperature_rtc_option != NULL) {
        lv_obj_set_style_border_color(s_temperature_rtc_option,
                                       ui_theme_get_color(selected == TOP_PANEL_TEMPERATURE_RTC_DS3231
                                                        ? UI_THEME_COLOR_ACCENT : UI_THEME_COLOR_BORDER),
                                       LV_PART_MAIN);
    }
    if (s_temperature_esp_option != NULL) {
        lv_obj_set_style_border_color(s_temperature_esp_option,
                                       ui_theme_get_color(selected == TOP_PANEL_TEMPERATURE_ESP32_S3
                                                        ? UI_THEME_COLOR_ACCENT : UI_THEME_COLOR_BORDER),
                                       LV_PART_MAIN);
    }
    if (s_temperature_ds18_option != NULL) {
        lv_obj_set_style_border_color(s_temperature_ds18_option,
                                       ui_theme_get_color(selected == TOP_PANEL_TEMPERATURE_DS18B20
                                                        ? UI_THEME_COLOR_ACCENT : UI_THEME_COLOR_BORDER),
                                       LV_PART_MAIN);
    }
}

static void config_apply_network_time_if_enabled(void)
{
    bool enabled = false;
    if (wifi_manager_get_network_time_enabled(&enabled) != ESP_OK || !enabled) {
        return;
    }

    struct tm network_time = {0};
    uint32_t generation = 0U;
    if (wifi_manager_get_network_time(&network_time, &generation) != ESP_OK ||
        generation == 0U ||
        generation == s_last_network_time_generation_applied) {
        return;
    }

    const esp_err_t error = device_monitor_request_rtc_set_time(&network_time);
    if (error == ESP_OK || error == ESP_ERR_NOT_SUPPORTED) {
        s_last_network_time_generation_applied = generation;
        if (error == ESP_OK) {
            ESP_LOGI("top_panel", "Queued RTC update from synchronized network time");
        }
    }
}

void top_panel_config_refresh(void)
{
    if (!s_created) {
        return;
    }

    const int64_t refresh_started_us = esp_timer_get_time();
    uint64_t wifi_elapsed_us = 0U;
    uint64_t rtc_elapsed_us = 0U;
    uint64_t temperature_elapsed_us = 0U;
    uint64_t page_elapsed_us = 0U;

    /* Configuration-page widgets are siblings under the drawer. Keep the
     * compact status bar live while the drawer is closed, but do not poll or
     * redraw hidden page content. */
    const bool main_page_visible = config_page_is_visible(s_main_page);
    const bool wifi_page_visible = config_page_is_visible(s_wifi_page);
    const bool web_server_page_visible = config_page_is_visible(s_web_server_page);
    const bool rtc_page_visible = config_page_is_visible(s_rtc_page);
    const bool temperature_page_visible = config_page_is_visible(s_temperature_page);

    const int64_t wifi_started_us = esp_timer_get_time();
    wifi_manager_status_t wifi_status = {0};
    const esp_err_t wifi_error = wifi_manager_get_status(&wifi_status);
    if (wifi_error == ESP_OK) {
        const bool connected = wifi_status.state == WIFI_MANAGER_STATE_CONNECTED;
        const bool connecting =
            wifi_status.state == WIFI_MANAGER_STATE_CONNECTING ||
            wifi_status.state == WIFI_MANAGER_STATE_OBTAINING_IP;

        status_bar_set_wifi_mode(connected, connecting, wifi_status.ap_active);

        if (main_page_visible) {
            if (connected && wifi_status.ssid[0] != '\0') {
                config_label_set_text_if_changed(s_wifi_value_label, wifi_status.ssid);
            } else if (connecting) {
                config_label_set_localized_text_if_changed(s_wifi_value_label, "Connecting...");
            } else if (wifi_status.ap_active) {
                config_label_set_localized_text_if_changed(s_wifi_value_label, "Recovery AP");
            } else {
                config_label_set_localized_text_if_changed(s_wifi_value_label, "Not connected");
            }
        }

        if (wifi_page_visible) {
            char wifi_message[96];
            if (connected && wifi_status.ip_address[0] != '\0') {
                (void)snprintf(wifi_message, sizeof(wifi_message),
                               "Connected: %s", wifi_status.ip_address);
            } else {
                (void)snprintf(wifi_message, sizeof(wifi_message), "%s",
                               wifi_manager_status_message(&wifi_status));
            }

            simple_ui_wifi_status_t ui_status = SIMPLE_UI_WIFI_IDLE;
            if (connected) {
                ui_status = SIMPLE_UI_WIFI_CONNECTED;
            } else if (connecting) {
                ui_status = SIMPLE_UI_WIFI_BUSY;
            } else if (wifi_status.state == WIFI_MANAGER_STATE_FAILED ||
                       wifi_status.state == WIFI_MANAGER_STATE_DISABLED) {
                ui_status = SIMPLE_UI_WIFI_ERROR;
            }
            simple_ui_set_wifi_status(wifi_message, ui_status);
        }

        if (wifi_page_visible) {
            if (s_saved_network_rows != NULL &&
                s_saved_network_overlay != NULL &&
                !lv_obj_is_hidden(s_saved_network_overlay)) {
                const bool connecting =
                    wifi_status.state == WIFI_MANAGER_STATE_CONNECTING ||
                    wifi_status.state == WIFI_MANAGER_STATE_OBTAINING_IP;
                const char *active_ssid = (connected || connecting)
                    ? wifi_status.ssid : "";
                if (!s_saved_network_rows_status_valid ||
                    s_saved_network_rows_connected != connected ||
                    s_saved_network_rows_connecting != connecting ||
                    strcmp(s_saved_network_rows_connected_ssid, active_ssid) != 0) {
                    config_saved_networks_refresh_rows();
                }
            }

            if (s_wifi_ap_info_label != NULL) {
                wifi_manager_ap_info_t ap_info = {0};
                if (wifi_manager_get_ap_info(&ap_info) == ESP_OK && ap_info.active) {
                    char ap_text[128];
                    (void)snprintf(ap_text, sizeof(ap_text), "AP: %s  PW: %s  %s",
                                   ap_info.ssid, ap_info.password,
                                   ap_info.ip_address);
                    config_label_set_text_if_changed(s_wifi_ap_info_label, ap_text);
                    lv_obj_set_style_text_color(s_wifi_ap_info_label,
                                                ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
                } else {
                    config_label_set_text_if_changed(s_wifi_ap_info_label,
                                                     "RECOVERY AP: OFF");
                    lv_obj_set_style_text_color(
                        s_wifi_ap_info_label,
                        ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
                }
            }
        }
    } else {
        status_bar_set_wifi_mode(false, false, false);
        if (main_page_visible) {
            config_label_set_localized_text_if_changed(s_wifi_value_label, "Unavailable");
        }
        if (wifi_page_visible) {
            simple_ui_set_wifi_status("Wi-Fi status is unavailable.",
                                      SIMPLE_UI_WIFI_ERROR);
            config_label_set_text_if_changed(s_wifi_ap_info_label,
                                             "RECOVERY AP: UNAVAILABLE");
        }
    }
    wifi_elapsed_us = (uint64_t)(esp_timer_get_time() - wifi_started_us);

    /* This check is intentionally independent of drawer visibility: a newly
     * synchronized network-time generation must still be applied to the RTC. */
    const int64_t network_time_started_us = esp_timer_get_time();
    config_apply_network_time_if_enabled();
    const uint64_t network_time_elapsed_us =
        (uint64_t)(esp_timer_get_time() - network_time_started_us);

    const int64_t rtc_started_us = esp_timer_get_time();
    struct tm rtc_time = {0};
    const esp_err_t rtc_error = rtc_editor_get_current_time(&rtc_time);
    if (rtc_error == ESP_OK) {
        char time_text[16];
        char date_text[20];
        if (!ui_time_format_format(time_text, sizeof(time_text),
                                   &rtc_time, false)) {
            (void)snprintf(time_text, sizeof(time_text), "--:--");
        }
        (void)strftime(date_text, sizeof(date_text), "%d/%m/%Y", &rtc_time);
        if (main_page_visible && s_rtc_value_label != NULL) {
            char summary[40];
            char formatted_time[16];
            if (ui_time_format_format(formatted_time, sizeof(formatted_time),
                                      &rtc_time, true)) {
                (void)snprintf(summary, sizeof(summary), "%s  %s",
                               formatted_time, date_text);
                config_label_set_text_if_changed(s_rtc_value_label, summary);
            }
        }
        status_bar_set_datetime(time_text, date_text);
    } else {
        if (main_page_visible) {
            config_label_set_localized_text_if_changed(s_rtc_value_label,
                                                        "RTC unavailable");
        }
        status_bar_clear_datetime_override();
    }
    rtc_elapsed_us = (uint64_t)(esp_timer_get_time() - rtc_started_us);

    const int64_t temperature_started_us = esp_timer_get_time();
    float temperature = 0.0f;
    const esp_err_t temperature_error = top_panel_temperature_read(&temperature);
    if (temperature_error == ESP_OK) {
        if (main_page_visible && s_temperature_value_label != NULL) {
            char summary[40];
            (void)snprintf(summary, sizeof(summary), "%s  %.1f°C",
                           top_panel_temperature_source_name(
                               top_panel_temperature_source_get()),
                           (double)temperature);
            config_label_set_text_if_changed(s_temperature_value_label, summary);
        }
        status_bar_set_temperature(true, temperature);
    } else {
        if (main_page_visible && s_temperature_value_label != NULL) {
            char summary[48];
            const char *unavailable_text =
                ui_language_get() == UI_LANGUAGE_INDONESIAN
                    ? "tidak tersedia" : "unavailable";
            (void)snprintf(summary, sizeof(summary), "%s %s",
                           top_panel_temperature_source_name(
                               top_panel_temperature_source_get()),
                           unavailable_text);
            config_label_set_text_if_changed(s_temperature_value_label, summary);
        }
        status_bar_set_temperature(false, 0.0f);
    }
    temperature_elapsed_us =
        (uint64_t)(esp_timer_get_time() - temperature_started_us);

    const int64_t page_started_us = esp_timer_get_time();
    if (wifi_page_visible) {
        config_refresh_saved_network_count();
        config_refresh_network_time_button();
        if (s_network_time_overlay != NULL) {
            config_update_network_time_popup();
        }
    }
    if (temperature_page_visible) {
        config_update_temperature_page();
    }
    if (web_server_page_visible) {
        config_update_web_server_page();
    }
    if (rtc_page_visible) {
        rtc_editor_refresh();
    }
    page_elapsed_us = (uint64_t)(esp_timer_get_time() - page_started_us);

    const uint64_t total_elapsed_us =
        (uint64_t)(esp_timer_get_time() - refresh_started_us);

    s_refresh_stats_count++;
    s_refresh_stats_total_us += total_elapsed_us;
    s_refresh_stats_wifi_us += wifi_elapsed_us;
    s_refresh_stats_rtc_us += rtc_elapsed_us;
    s_refresh_stats_network_time_us += network_time_elapsed_us;
    s_refresh_stats_temperature_us += temperature_elapsed_us;
    s_refresh_stats_page_us += page_elapsed_us;
    if (total_elapsed_us > s_refresh_stats_max_us) {
        s_refresh_stats_max_us = total_elapsed_us;
    }

    if (s_refresh_stats_count >= 5U) {
        ESP_LOGI(TAG,
                 "Top-panel refresh stats: samples=%lu avg=%llu us max=%llu us "
                 "wifi=%llu us rtc=%llu us network_time=%llu us "
                 "temperature=%llu us pages=%llu us",
                 (unsigned long)s_refresh_stats_count,
                 (unsigned long long)(s_refresh_stats_total_us / s_refresh_stats_count),
                 (unsigned long long)s_refresh_stats_max_us,
                 (unsigned long long)(s_refresh_stats_wifi_us / s_refresh_stats_count),
                 (unsigned long long)(s_refresh_stats_rtc_us / s_refresh_stats_count),
                 (unsigned long long)(s_refresh_stats_network_time_us / s_refresh_stats_count),
                 (unsigned long long)(s_refresh_stats_temperature_us / s_refresh_stats_count),
                 (unsigned long long)(s_refresh_stats_page_us / s_refresh_stats_count));
        s_refresh_stats_count = 0U;
        s_refresh_stats_total_us = 0U;
        s_refresh_stats_max_us = 0U;
        s_refresh_stats_wifi_us = 0U;
        s_refresh_stats_rtc_us = 0U;
        s_refresh_stats_network_time_us = 0U;
        s_refresh_stats_temperature_us = 0U;
        s_refresh_stats_page_us = 0U;
    }

    if (total_elapsed_us >= 5000U) {
        ESP_LOGW(TAG,
                 "Slow top-panel refresh: total=%llu us wifi=%llu us "
                 "network_time=%llu us rtc=%llu us temperature=%llu us "
                 "page=%llu us visible=%u%u%u%u%u",
                 (unsigned long long)total_elapsed_us,
                 (unsigned long long)wifi_elapsed_us,
                 (unsigned long long)network_time_elapsed_us,
                 (unsigned long long)rtc_elapsed_us,
                 (unsigned long long)temperature_elapsed_us,
                 (unsigned long long)page_elapsed_us,
                 main_page_visible ? 1U : 0U,
                 wifi_page_visible ? 1U : 0U,
                 web_server_page_visible ? 1U : 0U,
                 rtc_page_visible ? 1U : 0U,
                 temperature_page_visible ? 1U : 0U);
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
