#include "widgets/navigation_sidebar.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_components.h"
#include "widgets/ui_theme.h"
#include "custom_fonts.h"

#include <stdio.h>
#include <string.h>

#define SIDEBAR_COLLAPSED_WIDTH  38
#define SIDEBAR_EXPANDED_WIDTH   116
#define SIDEBAR_BUTTON_HEIGHT    25

/*
 * Sidebar icon positioning controls.
 *
 * COLLAPSED: icons are centered in the narrow button.
 * EXPANDED:  icons move to the left so the page label can sit beside them.
 *
 * These X/Y values are alignment offsets in pixels:
 *   +X = right, -X = left
 *   +Y = down,  -Y = up
 */
#define SIDEBAR_COLLAPSED_ICON_X       0
#define SIDEBAR_COLLAPSED_ICON_Y       0
#define SIDEBAR_EXPANDED_ICON_X        0
#define SIDEBAR_EXPANDED_ICON_Y        0

/* Text position while the sidebar is expanded. */
#define SIDEBAR_LABEL_EXPANDED_X       34
#define SIDEBAR_LABEL_EXPANDED_Y       0

/* Position of the list/expand symbol in the top toggle button. */
#define SIDEBAR_TOGGLE_ICON_X          0
#define SIDEBAR_TOGGLE_ICON_Y          0

#if SIBOS_CFG_LVGL_UI_ICON_GLYPH_TEST_MODE
static void navigation_sidebar_icon_test_timer_cb(lv_timer_t *timer);
#endif

static const char *s_page_labels[LVGL_MASTER_PAGE_COUNT] = {
    "Home",
    "Weather",
    "Charging",
    "Main Battery",
    "Discharging",
    "MCU Battery",
    "File Lists",
    "Web Users",
    "Firmware",
    "Terminal"
};

static const char *s_page_symbols[LVGL_MASTER_PAGE_COUNT] = {
    LV_SYMBOL_HOME,
    NULL,
    LV_SYMBOL_DOWNLOAD,
    NULL,
    LV_SYMBOL_UPLOAD,
    LV_SYMBOL_BATTERY_EMPTY,
    NULL, /* Filled Material Symbol: hard_drive_2. */
    NULL, /* Filled Material Symbol: groups. */
    NULL, /* Filled Material Symbol: memory. */
    NULL  /* Filled Material Symbol: terminal_2. */
};

static void sidebar_width_anim_cb(void *object, int32_t width)
{
    lv_obj_set_width((lv_obj_t *)object, width);
}

static void set_button_active_style(lv_obj_t *button, bool active)
{
    if (button == NULL) {
        return;
    }

    const lv_color_t border_color = active
        ? ui_theme_get_color(UI_THEME_COLOR_ACCENT)
        : ui_theme_get_color(UI_THEME_COLOR_BORDER);
    const lv_color_t current_border_color =
        lv_obj_get_style_border_color(button, LV_PART_MAIN);

    /* Static button styling is configured at creation; only the active
     * indicator changes during navigation. Avoid refreshing an unchanged
     * border because LVGL invalidates the object on every local style write. */
    if (!lv_color_eq(current_border_color, border_color)) {
        lv_obj_set_style_border_color(button, border_color, LV_PART_MAIN);
    }
}

/*
 * Keep icon placement in one place so the collapsed and expanded layouts
 * can be adjusted independently without hunting through the creation code.
 */
static void position_sidebar_item_icon(navigation_sidebar_item_t *item, bool expanded)
{
    if (item == NULL) {
        return;
    }

    lv_obj_t *icon = (item->custom_icon != NULL) ? item->custom_icon : item->icon_label;

    if (icon != NULL) {
        if (expanded) {
            /* Center each icon in the original collapsed-width strip. */
            const int32_t expanded_icon_x =
                (SIDEBAR_COLLAPSED_WIDTH - lv_obj_get_width(icon)) / 4
                + SIDEBAR_EXPANDED_ICON_X;
            lv_obj_align(icon, LV_ALIGN_LEFT_MID, expanded_icon_x, SIDEBAR_EXPANDED_ICON_Y);
        } else {
            lv_obj_align(icon, LV_ALIGN_CENTER, SIDEBAR_COLLAPSED_ICON_X, SIDEBAR_COLLAPSED_ICON_Y);
        }
    }

    if (item->text_label != NULL) {
        lv_obj_align(item->text_label, LV_ALIGN_LEFT_MID, SIDEBAR_LABEL_EXPANDED_X, SIDEBAR_LABEL_EXPANDED_Y);
    }
}

static void sidebar_toggle_event_cb(lv_event_t *event)
{
    navigation_sidebar_t *sidebar =
        (navigation_sidebar_t *)lv_event_get_user_data(event);
    if (sidebar == NULL || sidebar->root == NULL) {
        return;
    }

    sidebar->expanded = !sidebar->expanded;
    for (size_t i = 0; i < LVGL_MASTER_PAGE_COUNT; ++i) {
        if (sidebar->items[i].text_label != NULL) {
            /* Hidden labels are skipped by the incremental theme walk. Apply
             * the current palette before revealing them on sidebar expansion. */
            lv_obj_set_style_text_color(
                sidebar->items[i].text_label,
                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                LV_PART_MAIN);
            lv_obj_set_hidden(sidebar->items[i].text_label, !sidebar->expanded);
        }
        position_sidebar_item_icon(&sidebar->items[i], sidebar->expanded);
    }

    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, sidebar->root);
    lv_anim_set_exec_cb(&animation, sidebar_width_anim_cb);
    lv_anim_set_values(&animation, lv_obj_get_width(sidebar->root), 
                        sidebar->expanded ? SIDEBAR_EXPANDED_WIDTH : SIDEBAR_COLLAPSED_WIDTH);
    lv_anim_set_duration(&animation, 190);
    lv_anim_start(&animation);
}

static void sidebar_item_event_cb(lv_event_t *event)
{
    navigation_sidebar_item_t *item =
        (navigation_sidebar_item_t *)lv_event_get_user_data(event);
    if (item == NULL || item->owner == NULL) {
        return;
    }

    navigation_sidebar_t *sidebar = item->owner;
    if (sidebar->select_cb != NULL) {
        sidebar->select_cb(item->page, sidebar->user_data);
    }
}

static void create_sidebar_item(navigation_sidebar_t *sidebar, lv_obj_t *parent, lvgl_master_page_t page)
{
    navigation_sidebar_item_t *item = &sidebar->items[page];
    item->owner = sidebar;
    item->page = page;
    item->icon_label = NULL;
    item->custom_icon = NULL;
    item->text_label = NULL;

    item->button = ui_button_create_cancelable(parent);
    lv_obj_set_size(item->button, lv_pct(100), SIDEBAR_BUTTON_HEIGHT);
    lv_obj_set_style_bg_opa(item->button, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(item->button, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_border_width(item->button, 1, LV_PART_MAIN);
    lv_obj_set_style_border_color(item->button, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_radius(item->button, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(item->button, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(item->button, 0, LV_PART_MAIN);
    lv_obj_add_event_cb(item->button, sidebar_item_event_cb, LV_EVENT_CLICKED, item);

    if (page == LVGL_MASTER_PAGE_MAIN_BATTERY) {
        item->custom_icon = ui_custom_battery_icon_create(item->button);
    } else {
        item->icon_label = lv_label_create(item->button);
        if (page == LVGL_MASTER_PAGE_WEATHER) {
            static const char cloud_off[] = {(char)0xEE, (char)0x8B, (char)0x81, 0};
            lv_label_set_text(item->icon_label, cloud_off);
            lv_obj_set_style_text_font(item->icon_label, custom_font_get_material_weather(), LV_PART_MAIN);
        } else if (page == LVGL_MASTER_PAGE_FILE_LISTS) {
            /* Material Symbols Sharp: folder_open (U+E2C8), filled, 1-bpp. */
            static const char file_lists[] = "\xEE\x8B\x88";
            lv_label_set_text(item->icon_label, file_lists);
            lv_obj_set_style_text_font(item->icon_label, custom_font_get_material_folder_open(), LV_PART_MAIN);
        } else if (page == LVGL_MASTER_PAGE_LOGGED_USERS) {
            /* Material Symbols Rounded: groups (U+F233), filled. */
            static const char users[] = "\xEF\x88\xB3";
            lv_label_set_text(item->icon_label, users);
            lv_obj_set_style_text_font(item->icon_label, custom_font_get_material_sidebar(), LV_PART_MAIN);
        } else if (page == LVGL_MASTER_PAGE_FIRMWARE) {
            /* Material Symbols Rounded: memory (U+E322), filled. */
            static const char firmware[] = "\xEE\x8C\xA2";
            lv_label_set_text(item->icon_label, firmware);
            lv_obj_set_style_text_font(item->icon_label,
                                       custom_font_get_material_memory(),
                                       LV_PART_MAIN);
        } else if (page == LVGL_MASTER_PAGE_TERMINAL) {
            /* Material Symbols Rounded: terminal_2 (U+FFF8E), filled. */
            static const char terminal[] = "\xF3\xBF\xBE\x8E";
            lv_label_set_text(item->icon_label, terminal);
            lv_obj_set_style_text_font(item->icon_label, custom_font_get_material_sidebar(), LV_PART_MAIN);
        } else {
            lv_label_set_text(item->icon_label, s_page_symbols[page]);
            lv_obj_set_style_text_font(item->icon_label, UI_FONT_REGULAR(16), LV_PART_MAIN);
        }
        lv_obj_set_style_text_color(item->icon_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    }

    item->text_label = lv_label_create(item->button);
    lv_label_set_text(item->text_label, s_page_labels[page]);
    lv_obj_set_style_text_font(item->text_label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(item->text_label, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_hidden(item->text_label, true);

    position_sidebar_item_icon(item, sidebar->expanded);
}

void navigation_sidebar_create(navigation_sidebar_t *sidebar,
                               lv_obj_t *parent,
                               int32_t top,
                               int32_t height,
                               navigation_sidebar_select_cb_t select_cb,
                               void *user_data)
{
    if (sidebar == NULL || parent == NULL) {
        return;
    }

    sidebar->select_cb = select_cb;
    sidebar->user_data = user_data;
    sidebar->expanded = false;
    sidebar->active_page_valid = false;
#if SIBOS_CFG_LVGL_UI_ICON_GLYPH_TEST_MODE
    sidebar->icon_test_timer = NULL;
    sidebar->icon_test_step = 0U;
#endif

    sidebar->root = lv_obj_create(parent);
    lv_obj_set_size(sidebar->root, SIDEBAR_COLLAPSED_WIDTH, height);
    lv_obj_set_pos(sidebar->root, 0, top);
    lv_obj_set_style_bg_color(sidebar->root, lv_color_hex(UI_COLOR_PANEL), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sidebar->root, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(sidebar->root, lv_color_hex(UI_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(sidebar->root, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(sidebar->root, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(sidebar->root, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_row(sidebar->root, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(sidebar->root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(sidebar->root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(sidebar->root, false);

    /* The expander is intentionally the only filled button in the sidebar. */
    sidebar->toggle_button = ui_button_create_cancelable(sidebar->root);
    lv_obj_set_size(sidebar->toggle_button, lv_pct(100), 29);
    ui_theme_apply_gradient(sidebar->toggle_button,
                            UI_THEME_GRADIENT_SIDEBAR_TOGGLE,
                            LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sidebar->toggle_button, LV_OPA_COVER, LV_PART_MAIN);
    ui_theme_apply_gradient(sidebar->toggle_button,
                            UI_THEME_GRADIENT_SIDEBAR_TOGGLE,
                            LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(sidebar->toggle_button, LV_OPA_COVER,
                            LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_border_color(sidebar->toggle_button, ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_set_style_border_width(sidebar->toggle_button, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(sidebar->toggle_button, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(sidebar->toggle_button, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(sidebar->toggle_button, 0, LV_PART_MAIN);
    lv_obj_add_event_cb(sidebar->toggle_button, sidebar_toggle_event_cb, LV_EVENT_CLICKED, sidebar);

    sidebar->toggle_icon = lv_label_create(sidebar->toggle_button);
    lv_label_set_text(sidebar->toggle_icon, LV_SYMBOL_LIST);
    lv_obj_set_style_text_font(sidebar->toggle_icon, UI_FONT_REGULAR(16), LV_PART_MAIN);
    lv_obj_set_style_text_color(sidebar->toggle_icon, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(sidebar->toggle_icon, LV_ALIGN_CENTER, SIDEBAR_TOGGLE_ICON_X, SIDEBAR_TOGGLE_ICON_Y);

    sidebar->items_container = lv_obj_create(sidebar->root);
    lv_obj_set_size(sidebar->items_container, lv_pct(100), height - 32);
    lv_obj_set_style_bg_opa(sidebar->items_container, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(sidebar->items_container, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(sidebar->items_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(sidebar->items_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(sidebar->items_container, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(sidebar->items_container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(sidebar->items_container, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(sidebar->items_container, true);
    lv_obj_set_scroll_dir(sidebar->items_container, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sidebar->items_container, LV_SCROLLBAR_MODE_OFF);
    for (int page = 0; page < LVGL_MASTER_PAGE_COUNT; ++page) {
        create_sidebar_item(sidebar, sidebar->items_container, (lvgl_master_page_t)page);
    }
    navigation_sidebar_set_active(sidebar, LVGL_MASTER_PAGE_HOME);
#if SIBOS_CFG_LVGL_UI_ICON_GLYPH_TEST_MODE
    sidebar->icon_test_timer = lv_timer_create(
        navigation_sidebar_icon_test_timer_cb, 1000U, sidebar);
    if (sidebar->icon_test_timer != NULL) {
        navigation_sidebar_icon_test_timer_cb(sidebar->icon_test_timer);
    }
#endif
}

void navigation_sidebar_set_active(navigation_sidebar_t *sidebar, lvgl_master_page_t page)
{
    if (sidebar == NULL || page < 0 || page >= LVGL_MASTER_PAGE_COUNT) {
        return;
    }

    if (sidebar->active_page_valid && sidebar->active_page == page) {
        return;
    }

    if (sidebar->active_page_valid &&
        sidebar->active_page >= 0 &&
        sidebar->active_page < LVGL_MASTER_PAGE_COUNT) {
        set_button_active_style(
            sidebar->items[sidebar->active_page].button, false);
    }

    set_button_active_style(sidebar->items[page].button, true);
    sidebar->active_page = page;
    sidebar->active_page_valid = true;
}

void navigation_sidebar_set_battery(navigation_sidebar_t *sidebar,
                                     lvgl_battery_id_t battery,
                                     bool valid,
                                     float state_of_charge_percent)
{
    if (sidebar == NULL ||
        (battery != LVGL_BATTERY_MAIN && battery != LVGL_BATTERY_MCU)) return;
#if SIBOS_CFG_LVGL_UI_ICON_GLYPH_TEST_MODE
    (void)valid;
    (void)state_of_charge_percent;
    return;
#endif

    navigation_sidebar_item_t *item =
        &sidebar->items[battery == LVGL_BATTERY_MAIN
                            ? LVGL_MASTER_PAGE_MAIN_BATTERY
                            : LVGL_MASTER_PAGE_MCU_BATTERY];
    if (battery == LVGL_BATTERY_MAIN) {
        ui_custom_battery_icon_set_percent(item->custom_icon, valid,
                                           state_of_charge_percent);
        return;
    }

    lv_obj_t *icon = item->icon_label;
    if (icon == NULL) return;

    const char *symbol = LV_SYMBOL_BATTERY_EMPTY;
    if (valid && state_of_charge_percent >= 0.0f &&
        state_of_charge_percent <= 100.0f) {
        if (state_of_charge_percent >= 80.0f) symbol = LV_SYMBOL_BATTERY_FULL;
        else if (state_of_charge_percent >= 55.0f) symbol = LV_SYMBOL_BATTERY_3;
        else if (state_of_charge_percent >= 30.0f) symbol = LV_SYMBOL_BATTERY_2;
        else if (state_of_charge_percent >= 10.0f) symbol = LV_SYMBOL_BATTERY_1;
    }
    const char *current = lv_label_get_text(icon);
    if (current == NULL || strcmp(current, symbol) != 0) {
        lv_label_set_text(icon, symbol);
    }
}

void navigation_sidebar_set_mcu_battery(navigation_sidebar_t *sidebar,
                                         bool valid,
                                         float state_of_charge_percent)
{
    navigation_sidebar_set_battery(sidebar, LVGL_BATTERY_MCU, valid,
                                   state_of_charge_percent);
}

static void sidebar_set_material_weather_glyph(lv_obj_t *label, uint16_t codepoint)
{
    if (label == NULL) return;
    char utf8[4] = {
        (char)(0xE0U | (codepoint >> 12)),
        (char)(0x80U | ((codepoint >> 6) & 0x3FU)),
        (char)(0x80U | (codepoint & 0x3FU)),
        0
    };
    const char *current = lv_label_get_text(label);
    if (current == NULL || memcmp(current, utf8, sizeof(utf8)) != 0)
        lv_label_set_text(label, utf8);
}

#if SIBOS_CFG_LVGL_UI_ICON_GLYPH_TEST_MODE
static void navigation_sidebar_icon_test_timer_cb(lv_timer_t *timer)
{
    navigation_sidebar_t *sidebar =
        (navigation_sidebar_t *)lv_timer_get_user_data(timer);
    if (sidebar == NULL) return;

    static const ui_battery_icon_level_t main_battery_levels[] = {
        UI_BATTERY_ICON_EMPTY, UI_BATTERY_ICON_1, UI_BATTERY_ICON_2,
        UI_BATTERY_ICON_3, UI_BATTERY_ICON_4, UI_BATTERY_ICON_5,
        UI_BATTERY_ICON_FULL
    };
    static const char *const mcu_battery_symbols[] = {
        LV_SYMBOL_BATTERY_EMPTY, LV_SYMBOL_BATTERY_1,
        LV_SYMBOL_BATTERY_2, LV_SYMBOL_BATTERY_3,
        LV_SYMBOL_BATTERY_FULL
    };
    static const uint16_t weather_glyphs[] = {
        0xF157, /* clear day */
        0xF159, /* clear night */
        0xF172, /* partly cloudy day */
        0xF174, /* partly cloudy night */
        0xE818, /* fog */
        0xF176, /* rain */
        0xE2CD, /* snow */
        0xEBDB, /* thunderstorm */
        0xF15C, /* cloudy */
        0xE2C1, /* cloud off */
        0xEB5A  /* fetching */
    };

    const uint32_t step = sidebar->icon_test_step++;
    navigation_sidebar_item_t *main_battery =
        &sidebar->items[LVGL_MASTER_PAGE_MAIN_BATTERY];
    navigation_sidebar_item_t *mcu_battery =
        &sidebar->items[LVGL_MASTER_PAGE_MCU_BATTERY];
    navigation_sidebar_item_t *weather =
        &sidebar->items[LVGL_MASTER_PAGE_WEATHER];

    ui_custom_battery_icon_set_level(
        main_battery->custom_icon,
        main_battery_levels[step %
            (sizeof(main_battery_levels) / sizeof(main_battery_levels[0]))]);

    if (mcu_battery->icon_label != NULL) {
        const char *symbol = mcu_battery_symbols[
            step % (sizeof(mcu_battery_symbols) /
                    sizeof(mcu_battery_symbols[0]))];
        const char *current = lv_label_get_text(mcu_battery->icon_label);
        if (current == NULL || strcmp(current, symbol) != 0) {
            lv_label_set_text(mcu_battery->icon_label, symbol);
        }
    }

    sidebar_set_material_weather_glyph(
        weather->icon_label,
        weather_glyphs[step %
            (sizeof(weather_glyphs) / sizeof(weather_glyphs[0]))]);
}
#endif

void navigation_sidebar_set_weather(navigation_sidebar_t *sidebar,
                                    bool available, bool fetching,
                                    int weather_code, bool is_day)
{
    if (sidebar == NULL) return;
#if SIBOS_CFG_LVGL_UI_ICON_GLYPH_TEST_MODE
    (void)available;
    (void)fetching;
    (void)weather_code;
    (void)is_day;
    return;
#endif
    lv_obj_t *icon = sidebar->items[LVGL_MASTER_PAGE_WEATHER].icon_label;
    if (icon == NULL) return;
    uint16_t glyph = 0xE2C1;
    if (fetching && !available) glyph = 0xEB5A;
    else if (available) {
        if (weather_code == 0) glyph = is_day ? 0xF157 : 0xF159;
        else if (weather_code == 1 || weather_code == 2) glyph = is_day ? 0xF172 : 0xF174;
        else if (weather_code == 45 || weather_code == 48) glyph = 0xE818;
        else if ((weather_code >= 51 && weather_code <= 67) ||
                 (weather_code >= 80 && weather_code <= 82)) glyph = 0xF176;
        else if ((weather_code >= 71 && weather_code <= 77) ||
                 weather_code == 85 || weather_code == 86) glyph = 0xE2CD;
        else if (weather_code >= 95) glyph = 0xEBDB;
        else glyph = 0xF15C;
    }
    sidebar_set_material_weather_glyph(icon, glyph);
}
