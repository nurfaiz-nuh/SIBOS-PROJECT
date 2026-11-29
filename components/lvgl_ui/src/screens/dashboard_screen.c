#include "screens/dashboard_screen.h"
#include "widgets/ui_components.h"
#include "widgets/ui_theme.h"

#include <stdio.h>

static lv_obj_t *s_username_label;
static lv_obj_t *s_network_label;
static lv_obj_t *s_battery_label;
static lv_obj_t *s_state_label;

typedef struct {
    uint32_t color;
    const char *label;
    uint32_t text_color;
} display_reference_patch_t;

static void create_display_reference_row(lv_obj_t *parent,
                                         const display_reference_patch_t *patches,
                                         size_t count)
{
    if (parent == NULL || patches == NULL || count == 0U) {
        return;
    }

    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, lv_pct(100), 20);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(row, 3, LV_PART_MAIN);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(row, false);

    const int32_t patch_width_percent = (count == 4U) ? 24 : 15;
    for (size_t i = 0; i < count; ++i) {
        lv_obj_t *patch = lv_obj_create(row);
        lv_obj_set_size(patch, lv_pct(patch_width_percent), 20);
        lv_obj_set_style_bg_color(patch, lv_color_hex(patches[i].color), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(patch, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_width(patch, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(patch, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(patch, 0, LV_PART_MAIN);
        lv_obj_set_scrollable(patch, false);

        lv_obj_t *label = lv_label_create(patch);
        lv_label_set_text(label, patches[i].label);
        lv_obj_set_style_text_font(label, &lv_font_montserrat_10, LV_PART_MAIN);
        lv_obj_set_style_text_color(label, lv_color_hex(patches[i].text_color), LV_PART_MAIN);
        lv_obj_center(label);
    }
}

/*
 * Temporary master-screen reference patches. These use opaque, flat fills
 * (no gradients, transparency or theme-palette colors) so their appearance
 * can be compared with the page background on the physical ILI9341.
 */
static void create_display_color_reference(lv_obj_t *parent)
{
    static const display_reference_patch_t neutral_patches[] = {
        {0x404040, "40", 0xFFFFFF},
        {0x808080, "80", 0xFFFFFF},
        {0xC0C0C0, "C0", 0x101010},
        {0xF0F0F0, "F0", 0x101010}
    };
    static const display_reference_patch_t color_patches[] = {
        {0xFF0000, "R", 0xFFFFFF},
        {0x00FF00, "G", 0x101010},
        {0x0000FF, "B", 0xFFFFFF},
        {0x00FFFF, "C", 0x101010},
        {0xFF00FF, "M", 0xFFFFFF},
        {0xFFFF00, "Y", 0x101010}
    };

    if (parent == NULL) {
        return;
    }

    lv_obj_t *reference = lv_obj_create(parent);
    lv_obj_set_size(reference, lv_pct(100), 70);
    lv_obj_set_style_bg_opa(reference, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(reference, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(reference, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(reference, 3, LV_PART_MAIN);
    lv_obj_set_flex_flow(reference, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(reference, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(reference, false);

    lv_obj_t *heading = lv_label_create(reference);
    lv_label_set_text(heading, "DISPLAY COLOR CHECK");
    lv_obj_set_style_text_font(heading, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(heading, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);

    create_display_reference_row(reference, neutral_patches,
                                 sizeof(neutral_patches) / sizeof(neutral_patches[0]));
    create_display_reference_row(reference, color_patches,
                                 sizeof(color_patches) / sizeof(color_patches[0]));
}

static lv_obj_t *create_info_card(lv_obj_t *parent, const char *heading,
                                  const char *initial_value, lv_obj_t **value_out)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_set_size(card, lv_pct(48), 60);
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
    lv_label_set_text(value, initial_value);
    lv_obj_set_width(value, lv_pct(100));
    lv_obj_set_style_text_font(value, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(value, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(value, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    if (value_out != NULL) {
        *value_out = value;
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
    lv_label_set_text(s_username_label, "Guest");
    lv_obj_set_style_text_font(s_username_label, &lv_font_montserrat_22, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_username_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(s_username_label, LV_ALIGN_LEFT_MID, 0, 5);

    lv_obj_t *tagline = lv_label_create(welcome);
    lv_label_set_text(tagline, "ESP32 energy monitor");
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

    create_info_card(cards, "WI-FI NETWORK", "Not connected", &s_network_label);
    create_info_card(cards, "MAIN BATTERY", "Waiting for data", &s_battery_label);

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
    lv_label_set_text(s_state_label, "Waiting for telemetry");
    lv_obj_set_style_text_font(s_state_label, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_state_label, lv_color_hex(UI_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_align(s_state_label, LV_ALIGN_RIGHT_MID, 0, 0);

    /* Keep the temporary reference below the existing dashboard blocks. */
    create_display_color_reference(page);

    return page;
}

void dashboard_screen_set_status(const lvgl_master_status_t *status)
{
    if (status == NULL) {
        return;
    }

    if (s_username_label != NULL) {
        lv_label_set_text(s_username_label,
                          status->username != NULL && status->username[0] != '\0'
                              ? status->username : "Guest");
    }

    if (s_network_label != NULL) {
        if (status->wifi_connected && status->wifi_ssid != NULL &&
            status->wifi_ssid[0] != '\0') {
            lv_label_set_text(s_network_label, status->wifi_ssid);
        } else {
            lv_label_set_text(s_network_label,
                              status->wifi_connected ? "Connected" : "Not connected");
        }
    }

    if (s_state_label != NULL && status->system_state != NULL) {
        lv_label_set_text(s_state_label, status->system_state);
    }
}

void dashboard_screen_set_battery(const lvgl_master_battery_data_t *data)
{
    if (s_battery_label == NULL) {
        return;
    }

    if (data == NULL || !data->valid) {
        lv_label_set_text(s_battery_label, "Waiting for data");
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
    lv_label_set_text(s_battery_label, value);
}
