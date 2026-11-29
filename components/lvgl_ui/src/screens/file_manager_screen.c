#include "screens/file_manager_screen.h"
#include "widgets/ui_components.h"

#include <stdio.h>

static lv_obj_t *s_entries_container;

static void clear_children(lv_obj_t *parent)
{
    if (parent == NULL) {
        return;
    }

    lv_obj_t *child = lv_obj_get_child(parent, 0);
    while (child != NULL) {
        lv_obj_delete(child);
        child = lv_obj_get_child(parent, 0);
    }
}

static void add_file_row(lv_obj_t *parent, const lvgl_master_file_entry_t *entry)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, lv_pct(100), 28);
    lv_obj_set_style_bg_color(row, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(row, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_all(row, 4, LV_PART_MAIN);
    lv_obj_set_scrollable(row, false);

    lv_obj_t *icon = lv_label_create(row);
    lv_label_set_text(icon, entry->is_directory ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_FILE);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(icon, lv_color_hex(UI_COLOR_ACCENT), LV_PART_MAIN);
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *name = lv_label_create(row);
    lv_label_set_text(name, entry->name != NULL ? entry->name : "(unnamed)");
    lv_obj_set_width(name, lv_pct(67));
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(name, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(name, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 22, 0);

    if (!entry->is_directory) {
        char size_text[20];
        (void)snprintf(size_text, sizeof(size_text), "%llu B",
                       (unsigned long long)entry->size_bytes);
        lv_obj_t *size = lv_label_create(row);
        lv_label_set_text(size, size_text);
        lv_obj_set_style_text_font(size, &lv_font_montserrat_10, LV_PART_MAIN);
        lv_obj_set_style_text_color(size, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
        lv_obj_align(size, LV_ALIGN_RIGHT_MID, 0, 0);
    }
}

lv_obj_t *file_manager_screen_create(lv_obj_t *parent)
{
    lv_obj_t *page = ui_page_create(parent);
    if (page == NULL) {
        return NULL;
    }

    ui_page_add_header(page, "File Lists", "Browse files available to the device", UI_DEVICE_SOURCE_SD_CARD);

    lv_obj_t *path_card = lv_obj_create(page);
    lv_obj_set_size(path_card, lv_pct(100), 34);
    lv_obj_set_style_bg_color(path_card, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(path_card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(path_card, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(path_card, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(path_card, 6, LV_PART_MAIN);
    lv_obj_set_scrollable(path_card, false);

    lv_obj_t *path = lv_label_create(path_card);
    lv_label_set_text(path, LV_SYMBOL_SD_CARD "  /");
    lv_obj_set_style_text_font(path, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(path, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_center(path);

    s_entries_container = lv_obj_create(page);
    lv_obj_set_size(s_entries_container, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(s_entries_container, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_entries_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_entries_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_entries_container, 4, LV_PART_MAIN);
    lv_obj_set_flex_flow(s_entries_container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(s_entries_container, false);

    lvgl_master_file_entry_t empty = { .name = "No files loaded", .is_directory = false, .size_bytes = 0 };
    add_file_row(s_entries_container, &empty);
    return page;
}

void file_manager_screen_set_entries(const lvgl_master_file_entry_t *entries, size_t count)
{
    if (s_entries_container == NULL) {
        return;
    }

    clear_children(s_entries_container);

    if (entries == NULL || count == 0U) {
        lv_obj_t *empty = lv_label_create(s_entries_container);
        lv_label_set_text(empty, "No files or directories were supplied.");
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_10, LV_PART_MAIN);
        lv_obj_set_style_text_color(empty, lv_color_hex(UI_COLOR_MUTED), LV_PART_MAIN);
        return;
    }

    for (size_t i = 0; i < count; ++i) {
        add_file_row(s_entries_container, &entries[i]);
    }
}
