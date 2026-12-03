#include "screens/dashboard_screen.h"
#include "widgets/ui_components.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_language.h"

#include <stdio.h>
#include <string.h>

static lv_obj_t *s_username_label;
static lv_obj_t *s_network_label;
static lv_obj_t *s_battery_label;
static lv_obj_t *s_state_label;
static lv_obj_t *s_system_labels[9];

static void label_set_if_changed(lv_obj_t *label, const char *value);

static lv_obj_t *create_info_card(lv_obj_t *parent, const char *heading,
                                  const char *initial_value, lv_coord_t width,
                                  lv_obj_t **value_out)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_size(card, width, 60);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(card, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(card, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(card, 6, LV_PART_MAIN);
    lv_obj_set_scrollable(card, false);

    lv_obj_t *title = lv_label_create(card);
    lv_label_set_text(title, heading);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(title, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *value = lv_label_create(card);
    lv_label_set_text(value, ui_language_translate_text(initial_value));
    lv_obj_set_width(value, lv_pct(100));
    lv_obj_set_style_text_font(value, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(value, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(value, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    if (value_out != NULL) {
        *value_out = value;
        ui_language_mark_dynamic_label(value);
    }
    return card;
}

lv_obj_t *dashboard_screen_create(lv_obj_t *parent)
{
    lv_obj_t *page = ui_page_create(parent);
    if (page == NULL) {
        return NULL;
    }

    ui_page_add_header(page, "Home", "Your device at a glance", UI_DEVICE_SOURCE_DS3231);

    lv_obj_t *welcome = lv_obj_create(page);
    lv_obj_set_size(welcome, lv_pct(100), 70);
    ui_theme_apply_gradient(welcome, UI_THEME_GRADIENT_WELCOME, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(welcome, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(welcome, lv_color_hex(0x3E7F75), LV_PART_MAIN);
    lv_obj_set_style_border_width(welcome, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(welcome, 9, LV_PART_MAIN);
    lv_obj_set_style_pad_all(welcome, 7, LV_PART_MAIN);
    lv_obj_set_scrollable(welcome, false);

    lv_obj_t *eyebrow = lv_label_create(welcome);
    lv_label_set_text(eyebrow, "WELCOME BACK");
    lv_obj_set_style_text_font(eyebrow, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(eyebrow, lv_color_hex(0xB6EAD5), LV_PART_MAIN);
    lv_obj_align(eyebrow, LV_ALIGN_TOP_LEFT, 0, 0);

    s_username_label = lv_label_create(welcome);
    ui_language_mark_dynamic_label(s_username_label);
    lv_label_set_text(s_username_label, ui_language_translate_text("Guest"));
    lv_obj_set_style_text_font(s_username_label, &lv_font_montserrat_22, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_username_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_username_label, LV_ALIGN_LEFT_MID, 0, 5);

    lv_obj_t *tagline = lv_label_create(welcome);
    lv_label_set_text(tagline, "ESP32 solar energy monitor");
    lv_obj_set_style_text_font(tagline, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(tagline, lv_color_hex(0xB6D2CC), LV_PART_MAIN);
    lv_obj_align(tagline, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

    lv_obj_t *cards = lv_obj_create(page);
    lv_obj_set_size(cards, lv_pct(100), 64);
    lv_obj_set_style_bg_opa(cards, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(cards, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(cards, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(cards, 6, LV_PART_MAIN);
    lv_obj_set_flex_flow(cards, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cards, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(cards, false);

    create_info_card(cards, "WI-FI NETWORK", "Not connected", lv_pct(48), &s_network_label);
    create_info_card(cards, "MAIN BATTERY", "Waiting for data", lv_pct(48), &s_battery_label);

    lv_obj_t *state_card = lv_obj_create(page);
    lv_obj_set_size(state_card, lv_pct(100), 44);
    lv_obj_set_style_bg_color(state_card, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(state_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(state_card, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(state_card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(state_card, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(state_card, 6, LV_PART_MAIN);
    lv_obj_set_scrollable(state_card, false);

    lv_obj_t *state_title = lv_label_create(state_card);
    lv_label_set_text(state_title, "SYSTEM STATUS");
    lv_obj_set_style_text_font(state_title, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(state_title, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_align(state_title, LV_ALIGN_LEFT_MID, 0, 0);

    s_state_label = lv_label_create(state_card);
    ui_language_mark_dynamic_label(s_state_label);
    lv_label_set_text(s_state_label,
                      ui_language_translate_text("Waiting for telemetry"));
    lv_obj_set_style_text_font(s_state_label, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_state_label, lv_color_hex(UI_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_align(s_state_label, LV_ALIGN_RIGHT_MID, 0, 0);

    lv_obj_t *monitor_heading = lv_label_create(page);
    lv_label_set_text(monitor_heading, "SYSTEM MONITOR");
    lv_obj_set_style_text_font(monitor_heading, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(monitor_heading, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);

    lv_obj_t *monitor_cards = lv_obj_create(page);
    lv_obj_set_size(monitor_cards, lv_pct(100), 324);
    lv_obj_set_style_bg_opa(monitor_cards, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(monitor_cards, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(monitor_cards, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(monitor_cards, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_column(monitor_cards, 6, LV_PART_MAIN);
    lv_obj_set_flex_flow(monitor_cards, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(monitor_cards, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(monitor_cards, false);

    create_info_card(monitor_cards, "INTERNAL SRAM", "Waiting",
                     lv_pct(48), &s_system_labels[0]);
    create_info_card(monitor_cards, "PSRAM", "Waiting",
                     lv_pct(48), &s_system_labels[1]);
    /* Wide 2-column card gives all three temperature sources room to fit. */
    create_info_card(monitor_cards, "TEMPERATURE", "Waiting",
                     lv_pct(100), &s_system_labels[2]);
    create_info_card(monitor_cards, "NVS FLASH", "Waiting",
                     lv_pct(48), &s_system_labels[3]);
    create_info_card(monitor_cards, "SD CARD", "Waiting",
                     lv_pct(48), &s_system_labels[4]);
    /* MCU battery voltage remains available elsewhere; omit this home card. */
    create_info_card(monitor_cards, "SPIFFS FLASH", "Waiting",
                     lv_pct(48), &s_system_labels[5]);
    create_info_card(monitor_cards, "UPTIME", "Waiting",
                     lv_pct(48), &s_system_labels[6]);
    create_info_card(monitor_cards, "CORE 0 TASK STACK", "Waiting",
                     lv_pct(48), &s_system_labels[7]);
    create_info_card(monitor_cards, "CORE 1 TASK STACK", "Waiting",
                     lv_pct(48), &s_system_labels[8]);

    return page;
}

void dashboard_screen_set_status(const lvgl_master_status_t *status)
{
    if (status == NULL) {
        return;
    }

    if (s_username_label != NULL) {
        label_set_if_changed(s_username_label,
                             status->username != NULL && status->username[0] != '\0'
                                 ? status->username
                                 : ui_language_translate_text("Guest"));
    }

    if (s_network_label != NULL) {
        if (status->wifi_connected && status->wifi_ssid != NULL &&
            status->wifi_ssid[0] != '\0') {
            label_set_if_changed(s_network_label, status->wifi_ssid);
        } else {
            label_set_if_changed(s_network_label,
                                 ui_language_translate_text(
                                     status->wifi_connected ? "Connected" : "Not connected"));
        }
    }

    if (s_state_label != NULL && status->system_state != NULL) {
        label_set_if_changed(s_state_label,
                             ui_language_translate_text(status->system_state));
    }
}

static void label_set_if_changed(lv_obj_t *label, const char *value)
{
    if (label == NULL || value == NULL) return;
    const char *current = lv_label_get_text(label);
    if (current == NULL || strcmp(current, value) != 0) {
        lv_label_set_text(label, value);
    }
}

static void format_bytes_compact(uint64_t bytes, char *out, size_t out_size)
{
    if (bytes >= 1024ULL * 1024ULL) {
        (void)snprintf(out, out_size, "%.1fM",
                       (double)bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        (void)snprintf(out, out_size, "%.0fK",
                       (double)bytes / 1024.0);
    } else {
        (void)snprintf(out, out_size, "%lluB", (unsigned long long)bytes);
    }
}

void dashboard_screen_set_system_monitor(const device_data_snapshot_t *snapshot)
{
    if (snapshot == NULL) return;

    char value[72];
    char free_text[16];
    char total_text[16];

    if (snapshot->system.internal_sram.valid) {
        format_bytes_compact(snapshot->system.internal_sram.free_bytes,
                             free_text, sizeof(free_text));
        format_bytes_compact(snapshot->system.internal_sram.total_bytes,
                             total_text, sizeof(total_text));
        (void)snprintf(value, sizeof(value), "%s / %s free",
                       free_text, total_text);
    } else {
        (void)snprintf(value, sizeof(value), "Unavailable");
    }
    label_set_if_changed(s_system_labels[0], value);

    if (snapshot->system.psram.valid) {
        format_bytes_compact(snapshot->system.psram.free_bytes,
                             free_text, sizeof(free_text));
        format_bytes_compact(snapshot->system.psram.total_bytes,
                             total_text, sizeof(total_text));
        (void)snprintf(value, sizeof(value), "%s / %s free",
                       free_text, total_text);
    } else {
        (void)snprintf(value, sizeof(value), "Unavailable");
    }
    label_set_if_changed(s_system_labels[1], value);

    char rtc_temperature_text[12] = "--";
    char mcu_temperature_text[12] = "--";
    char ds18b20_temperature_text[12] = "--";
    if (snapshot->rtc_temperature_valid) {
        (void)snprintf(rtc_temperature_text, sizeof(rtc_temperature_text),
                       "%.1f", (double)snapshot->rtc_temperature_c);
    }
    if (snapshot->mcu_temperature_valid) {
        (void)snprintf(mcu_temperature_text, sizeof(mcu_temperature_text),
                       "%.1f", (double)snapshot->mcu_temperature_c);
    }
    if (snapshot->ds18b20_temperature_valid) {
        (void)snprintf(ds18b20_temperature_text,
                       sizeof(ds18b20_temperature_text), "%.1f",
                       (double)snapshot->ds18b20_temperature_c);
    }
    (void)snprintf(value, sizeof(value), "RTC %s  MCU %s  DS18B20 %s C",
                   rtc_temperature_text, mcu_temperature_text,
                   ds18b20_temperature_text);
    label_set_if_changed(s_system_labels[2], value);

    if (snapshot->system.nvs.valid) {
        (void)snprintf(value, sizeof(value), "%lu / %lu entries",
                       (unsigned long)snapshot->system.nvs.used_entries,
                       (unsigned long)snapshot->system.nvs.total_entries);
    } else {
        (void)snprintf(value, sizeof(value), "Unavailable");
    }
    label_set_if_changed(s_system_labels[3], value);

    if (!snapshot->system.sd.enabled) {
        (void)snprintf(value, sizeof(value), "Disabled");
    } else if (!snapshot->system.sd.mounted) {
        (void)snprintf(value, sizeof(value), "Not mounted");
    } else if (snapshot->system.sd.valid) {
        format_bytes_compact(snapshot->system.sd.free_bytes,
                             free_text, sizeof(free_text));
        (void)snprintf(value, sizeof(value), "%s free", free_text);
    } else {
        (void)snprintf(value, sizeof(value), "Mounted, no stats");
    }
    label_set_if_changed(s_system_labels[4], value);

    if (!snapshot->system.spiffs.partition_present) {
        (void)snprintf(value, sizeof(value), "Not present");
    } else if (snapshot->system.spiffs.mounted && snapshot->system.spiffs.valid) {
        format_bytes_compact(snapshot->system.spiffs.used_bytes,
                             free_text, sizeof(free_text));
        format_bytes_compact(snapshot->system.spiffs.total_bytes,
                             total_text, sizeof(total_text));
        (void)snprintf(value, sizeof(value), "%s / %s used",
                       free_text, total_text);
    } else {
        format_bytes_compact(snapshot->system.spiffs.partition_size_bytes,
                             total_text, sizeof(total_text));
        (void)snprintf(value, sizeof(value), "Not mounted · %s reserved",
                       total_text);
    }
    label_set_if_changed(s_system_labels[5], value);

    const uint32_t uptime = snapshot->system.uptime_seconds;
    const uint32_t days = uptime / 86400U;
    const uint32_t hours = (uptime % 86400U) / 3600U;
    const uint32_t minutes = (uptime % 3600U) / 60U;
    (void)snprintf(value, sizeof(value), "%lu d %02lu:%02lu",
                   (unsigned long)days, (unsigned long)hours,
                   (unsigned long)minutes);
    label_set_if_changed(s_system_labels[6], value);

    const sys_mon_task_stack_stats_t *stack_stats[2] = {
        &snapshot->system.task_stacks.core0_stack,
        &snapshot->system.task_stacks.core1_stack,
    };
    for (size_t i = 0; i < 2U; ++i) {
        if (stack_stats[i]->valid) {
            format_bytes_compact(stack_stats[i]->minimum_free_bytes,
                                 free_text, sizeof(free_text));
            format_bytes_compact(stack_stats[i]->total_bytes,
                                 total_text, sizeof(total_text));
            char used_text[16];
            format_bytes_compact(stack_stats[i]->peak_used_bytes,
                                 used_text, sizeof(used_text));
            (void)snprintf(value, sizeof(value),
                           "Min free %s / %s\nPeak used %s",
                           free_text, total_text, used_text);
        } else {
            (void)snprintf(value, sizeof(value), "Unavailable");
        }
        label_set_if_changed(s_system_labels[7U + i], value);
    }
}

void dashboard_screen_set_battery(const lvgl_master_battery_data_t *data)
{
    if (s_battery_label == NULL) {
        return;
    }

    if (data == NULL || !data->valid) {
        label_set_if_changed(s_battery_label,
                             ui_language_translate_text("Waiting for data"));
        return;
    }

    char value[40];
    if (data->state_of_charge_percent >= 0.0f &&
        data->state_of_charge_percent <= 100.0f) {
        (void)snprintf(value, sizeof(value), "%.1f V  /  %.0f%%",
                       (double)data->voltage_v,
                       (double)data->state_of_charge_percent);
    } else {
        (void)snprintf(value, sizeof(value), "%.1f V", (double)data->voltage_v);
    }
    label_set_if_changed(s_battery_label, value);
}
