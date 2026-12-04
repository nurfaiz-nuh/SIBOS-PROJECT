#include "screens/file_manager_screen.h"
#include "widgets/ui_language.h"
#include "widgets/ui_components.h"
#include "widgets/ui_theme.h"

#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "storage_manager.h"
#include "web_auth.h"

#define FILE_MANAGER_ROW_HEIGHT       21
#define FILE_MANAGER_UNLOCK_ATTEMPTS  5U
#define FILE_MANAGER_LOCKOUT_MS      30000U
#define FILE_MANAGER_PREVIEW_SIZE    512U

typedef enum {
    FILE_MANAGER_SOURCE_SD = 0,
    FILE_MANAGER_SOURCE_NVS
} file_manager_source_t;

static lv_obj_t *s_page;
static lv_obj_t *s_sd_tab;
static lv_obj_t *s_nvs_tab;
static lv_obj_t *s_breadcrumb_label;
static lv_obj_t *s_status_label;
static lv_obj_t *s_up_button;
static lv_obj_t *s_entries_container;
static lv_obj_t *s_unlock_overlay;
static lv_obj_t *s_unlock_textarea;
static lv_obj_t *s_unlock_keyboard;
static lv_obj_t *s_unlock_status_label;
static lv_obj_t *s_unlock_button;
static lv_obj_t *s_preview_overlay;
static lv_timer_t *s_unlock_timer;

static file_manager_source_t s_source = FILE_MANAGER_SOURCE_SD;
static char s_sd_path[STORAGE_MANAGER_SD_PATH_MAX];
static char s_nvs_namespace[NVS_NS_NAME_MAX_SIZE];
static storage_manager_entry_t s_entries[STORAGE_MANAGER_ENTRY_LIMIT];
static size_t s_entry_count;
static bool s_nvs_access_unlocked;
static bool s_unlock_pending;
static volatile bool s_unlock_cancelled;
static volatile bool s_unlock_worker_cancelled;
static volatile bool s_unlock_worker_done;
static volatile esp_err_t s_unlock_worker_result = ESP_FAIL;
static char s_unlock_password[129];
static unsigned s_unlock_failed_attempts;
static bool s_unlock_local_lockout;
static uint32_t s_unlock_lockout_started;

static void file_manager_load_sd_directory(void);
static void file_manager_load_nvs_namespaces(void);
static void file_manager_load_nvs_keys(void);
static void file_manager_entry_event_cb(lv_event_t *event);
static void file_manager_preview_close_event_cb(lv_event_t *event);
static void file_manager_update_tabs(void);
static void file_manager_open_unlock_popup(void);
static void file_manager_unlock_cancel_event_cb(lv_event_t *event);
static void file_manager_close_unlock_popup(void);
static void file_manager_close_preview(void);

static void file_manager_set_status(const char *text, uint32_t color)
{
    if (s_status_label == NULL) {
        return;
    }
    lv_label_set_text(s_status_label,
                       ui_language_translate_text(text != NULL ? text : ""));
    const lv_color_t status_color = color == UI_COLOR_GREEN
        ? ui_theme_get_color(UI_THEME_COLOR_GREEN)
        : lv_color_hex(color);
    lv_obj_set_style_text_color(s_status_label, status_color, LV_PART_MAIN);
}

static void file_manager_clear_entries(void)
{
    if (s_entries_container == NULL) {
        return;
    }

    lv_obj_t *child = lv_obj_get_child(s_entries_container, 0);
    while (child != NULL) {
        lv_obj_delete(child);
        child = lv_obj_get_child(s_entries_container, 0);
    }
}

static void file_manager_update_breadcrumb(void)
{
    if (s_breadcrumb_label == NULL) {
        return;
    }

    char breadcrumb[STORAGE_MANAGER_SD_PATH_MAX + NVS_NS_NAME_MAX_SIZE + 24U];
    if (s_source == FILE_MANAGER_SOURCE_SD) {
        if (s_sd_path[0] == '\0') {
            (void)snprintf(breadcrumb, sizeof(breadcrumb),
                           LV_SYMBOL_SD_CARD "  /");
        } else {
            (void)snprintf(breadcrumb, sizeof(breadcrumb),
                           LV_SYMBOL_SD_CARD "  /%s", s_sd_path);
        }
        lv_label_set_text(s_breadcrumb_label, breadcrumb);
        if (s_up_button != NULL) {
            if (s_sd_path[0] == '\0') {
                lv_obj_add_state(s_up_button, LV_STATE_DISABLED);
            } else {
                lv_obj_remove_state(s_up_button, LV_STATE_DISABLED);
            }
        }
    } else {
        if (s_nvs_namespace[0] == '\0') {
            (void)snprintf(breadcrumb, sizeof(breadcrumb),
                           LV_SYMBOL_FLASH "  NVS /");
        } else {
            (void)snprintf(breadcrumb, sizeof(breadcrumb),
                           LV_SYMBOL_FLASH "  NVS /%s", s_nvs_namespace);
        }
        lv_label_set_text(s_breadcrumb_label, breadcrumb);
        if (s_up_button != NULL) {
            if (s_nvs_namespace[0] == '\0') {
                lv_obj_add_state(s_up_button, LV_STATE_DISABLED);
            } else {
                lv_obj_remove_state(s_up_button, LV_STATE_DISABLED);
            }
        }
    }
}

static lv_obj_t *file_manager_create_button(lv_obj_t *parent,
                                            const char *text,
                                            lv_event_cb_t callback,
                                            void *user_data)
{
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_style_bg_color(button, ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(button,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(button, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_all(button, 1, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(button, 0, LV_PART_MAIN);

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_center(label);

    if (callback != NULL) {
        lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, user_data);
    }
    return button;
}

static void file_manager_render_entries(void)
{
    file_manager_clear_entries();

    if (s_entries_container == NULL) {
        return;
    }
    if (s_entry_count == 0U) {
        lv_obj_t *empty = lv_label_create(s_entries_container);
        lv_label_set_text(empty, "This location is empty.");
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_10, LV_PART_MAIN);
        lv_obj_set_style_text_color(empty,
                                    ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                    LV_PART_MAIN);
        return;
    }

    for (size_t index = 0U; index < s_entry_count; ++index) {
        const storage_manager_entry_t *entry = &s_entries[index];
        lv_obj_t *row = lv_button_create(s_entries_container);
        lv_obj_set_size(row, lv_pct(100), FILE_MANAGER_ROW_HEIGHT);
        lv_obj_set_style_bg_color(row, ui_theme_get_color(UI_THEME_COLOR_CARD),
                                  LV_PART_MAIN);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(row,
                                      ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                      LV_PART_MAIN);
        lv_obj_set_style_border_width(row, 1, LV_PART_MAIN);
        lv_obj_set_style_radius(row, 4, LV_PART_MAIN);
        lv_obj_set_style_pad_all(row, 2, LV_PART_MAIN);
        lv_obj_set_style_shadow_width(row, 0, LV_PART_MAIN);

        const bool is_directory =
            entry->type == STORAGE_ENTRY_SD_DIRECTORY ||
            entry->type == STORAGE_ENTRY_NVS_NAMESPACE;
        const char *symbol = is_directory
                                 ? LV_SYMBOL_DIRECTORY
                                 : (entry->type == STORAGE_ENTRY_NVS_KEY
                                        ? LV_SYMBOL_FILE : LV_SYMBOL_FILE);
        lv_obj_t *icon = lv_label_create(row);
        lv_label_set_text(icon, symbol);
        lv_obj_set_style_text_font(icon, &lv_font_montserrat_10, LV_PART_MAIN);
        lv_obj_set_style_text_color(icon, ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                    LV_PART_MAIN);
        lv_obj_align(icon, LV_ALIGN_LEFT_MID, 1, 0);

        lv_obj_t *name = lv_label_create(row);
        ui_language_mark_dynamic_label(name);
        lv_label_set_text(name, entry->name);
        lv_obj_set_width(name, lv_pct(66));
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_font(name, &lv_font_montserrat_10, LV_PART_MAIN);
        lv_obj_set_style_text_color(name, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                    LV_PART_MAIN);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 18, 0);

        char detail[24];
        if (entry->type == STORAGE_ENTRY_NVS_KEY) {
            (void)snprintf(detail, sizeof(detail), "%s",
                           storage_manager_nvs_type_name(entry->nvs_type));
        } else if (entry->type == STORAGE_ENTRY_SD_FILE) {
            if (entry->size_bytes < 1024ULL) {
                (void)snprintf(detail, sizeof(detail), "%llu B",
                               (unsigned long long)entry->size_bytes);
            } else if (entry->size_bytes < 1024ULL * 1024ULL) {
                (void)snprintf(detail, sizeof(detail), "%.1f KB",
                               (double)entry->size_bytes / 1024.0);
            } else {
                (void)snprintf(detail, sizeof(detail), "%.1f MB",
                               (double)entry->size_bytes / (1024.0 * 1024.0));
            }
        } else {
            detail[0] = '\0';
        }

        lv_obj_t *meta = lv_label_create(row);
        ui_language_mark_dynamic_label(meta);
        lv_label_set_text(meta, detail);
        lv_obj_set_style_text_font(meta, &lv_font_montserrat_8, LV_PART_MAIN);
        lv_obj_set_style_text_color(meta, ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                    LV_PART_MAIN);
        lv_obj_align(meta, LV_ALIGN_RIGHT_MID, -2, 0);

        lv_obj_add_event_cb(row, file_manager_entry_event_cb,
                            LV_EVENT_CLICKED, (void *)(intptr_t)index);
    }
}

static void file_manager_close_overlay(lv_obj_t **overlay)
{
    if (overlay != NULL && *overlay != NULL) {
        lv_obj_t *object = *overlay;
        *overlay = NULL;
        lv_obj_delete(object);
    }
}

static void file_manager_overlay_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }
    lv_obj_t *target = lv_event_get_target_obj(event);
    if (target == s_preview_overlay) {
        file_manager_close_preview();
    } else if (target == s_unlock_overlay && !s_unlock_pending) {
        file_manager_unlock_cancel_event_cb(event);
    }
}

static void file_manager_close_preview(void)
{
    file_manager_close_overlay(&s_preview_overlay);
}

static void file_manager_show_preview(const char *title,
                                      const char *content)
{
    file_manager_close_preview();

    lv_display_t *display = lv_display_get_default();
    if (display == NULL) {
        return;
    }
    lv_obj_t *top = lv_display_get_layer_top(display);
    s_preview_overlay = lv_obj_create(top);
    lv_obj_set_size(s_preview_overlay,
                    lv_display_get_horizontal_resolution(display),
                    lv_display_get_vertical_resolution(display));
    lv_obj_set_pos(s_preview_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_preview_overlay, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_preview_overlay, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_preview_overlay, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_preview_overlay, 0, LV_PART_MAIN);
    lv_obj_add_event_cb(s_preview_overlay, file_manager_overlay_event_cb,
                        LV_EVENT_CLICKED, NULL);

    lv_obj_t *dialog = lv_obj_create(s_preview_overlay);
    lv_obj_set_size(dialog, 286, 188);
    lv_obj_center(dialog);
    lv_obj_set_style_bg_color(dialog, ui_theme_get_color(UI_THEME_COLOR_PANEL),
                               LV_PART_MAIN);
    lv_obj_set_style_bg_opa(dialog, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(dialog,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_width(dialog, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(dialog, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dialog, 7, LV_PART_MAIN);
    lv_obj_set_scrollable(dialog, false);

    lv_obj_t *heading = lv_label_create(dialog);
    ui_language_mark_dynamic_label(heading);
    lv_label_set_text(heading, title != NULL ? title : "Preview");
    lv_obj_set_width(heading, 264);
    lv_label_set_long_mode(heading, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(heading, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(heading, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_align(heading, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *body = lv_obj_create(dialog);
    lv_obj_set_size(body, 264, 124);
    lv_obj_set_pos(body, 0, 25);
    lv_obj_set_style_bg_color(body, ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(body, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(body, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_all(body, 5, LV_PART_MAIN);
    lv_obj_set_scrollable(body, true);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);

    lv_obj_t *text = lv_label_create(body);
    ui_language_mark_dynamic_label(text);
    lv_label_set_text(text, content != NULL ? content : "");
    lv_obj_set_width(text, 252);
    lv_label_set_long_mode(text, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(text, &lv_font_montserrat_10, LV_PART_MAIN);
    lv_obj_set_style_text_color(text, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);

    lv_obj_t *close = file_manager_create_button(
        dialog, "CLOSE", file_manager_preview_close_event_cb, NULL);
    lv_obj_set_size(close, 76, 22);
    lv_obj_align(close, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

static void file_manager_preview_close_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        file_manager_close_preview();
    }
}

static void file_manager_entry_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) {
        return;
    }

    const size_t index = (size_t)(intptr_t)lv_event_get_user_data(event);
    if (index >= s_entry_count) {
        return;
    }

    const storage_manager_entry_t *entry = &s_entries[index];
    if (s_source == FILE_MANAGER_SOURCE_SD) {
        if (entry->type == STORAGE_ENTRY_SD_DIRECTORY) {
            char next_path[sizeof(s_sd_path)];
            const int path_length = snprintf(
                next_path, sizeof(next_path), "%s%s%s",
                s_sd_path, s_sd_path[0] == '\0' ? "" : "/",
                entry->name);
            if (path_length < 0 || (size_t)path_length >= sizeof(next_path)) {
                file_manager_set_status("Folder path is too long.", UI_COLOR_RED);
                return;
            }
            (void)strlcpy(s_sd_path, next_path, sizeof(s_sd_path));
            file_manager_load_sd_directory();
            return;
        }

        char preview[FILE_MANAGER_PREVIEW_SIZE] = {0};
        uint64_t file_size = 0U;
        char relative_path[STORAGE_MANAGER_SD_PATH_MAX] = {0};
        const int path_length = snprintf(
            relative_path, sizeof(relative_path), "%s%s%s",
            s_sd_path, s_sd_path[0] == '\0' ? "" : "/",
            entry->name);
        if (path_length < 0 || (size_t)path_length >= sizeof(relative_path)) {
            file_manager_set_status("File path is too long.", UI_COLOR_RED);
            return;
        }

        const esp_err_t error = storage_manager_sd_read_preview(
            relative_path, preview, sizeof(preview), &file_size);
        if (error != ESP_OK) {
            file_manager_set_status("Could not read this file.", UI_COLOR_RED);
            return;
        }

        char heading[STORAGE_MANAGER_ENTRY_NAME_MAX + 16U];
        (void)snprintf(heading, sizeof(heading), "%s (%llu B)",
                       entry->name, (unsigned long long)file_size);
        file_manager_show_preview(heading, preview);
        memset(preview, 0, sizeof(preview));
        return;
    }

    if (!s_nvs_access_unlocked || !storage_manager_nvs_is_unlocked()) {
        file_manager_set_status("NVS is locked. Unlock as administrator.",
                                UI_COLOR_ORANGE);
        return;
    }

    if (entry->type == STORAGE_ENTRY_NVS_NAMESPACE) {
        (void)strlcpy(s_nvs_namespace, entry->name, sizeof(s_nvs_namespace));
        file_manager_load_nvs_keys();
        return;
    }

    if (entry->type == STORAGE_ENTRY_NVS_KEY) {
        char value[256] = {0};
        uint64_t stored_size = 0U;
        nvs_type_t type = NVS_TYPE_ANY;
        const esp_err_t error = storage_manager_nvs_read_value(
            s_nvs_namespace, entry->name, value, sizeof(value),
            &stored_size, &type);
        if (error != ESP_OK) {
            file_manager_set_status("Could not read NVS entry.", UI_COLOR_RED);
            memset(value, 0, sizeof(value));
            return;
        }
        char heading[STORAGE_MANAGER_ENTRY_NAME_MAX + 32U];
        (void)snprintf(heading, sizeof(heading), "%s · %s · %llu B",
                       entry->name, storage_manager_nvs_type_name(type),
                       (unsigned long long)stored_size);
        file_manager_show_preview(heading, value);
        memset(value, 0, sizeof(value));
    }
}

static void file_manager_load_sd_directory(void)
{
    s_source = FILE_MANAGER_SOURCE_SD;
    file_manager_update_breadcrumb();
    file_manager_clear_entries();

    bool truncated = false;
    esp_err_t error = storage_manager_sd_list(
        s_sd_path, s_entries, STORAGE_MANAGER_ENTRY_LIMIT,
        &s_entry_count, &truncated);
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_SD_CARD,
        storage_manager_sd_is_mounted()
            ? UI_DEVICE_STATUS_GREEN : UI_DEVICE_STATUS_RED);
    ui_page_set_device_status(UI_DEVICE_SOURCE_NVS_FLASH,
                              UI_DEVICE_STATUS_GREEN);
    if (error != ESP_OK) {
        if (error == ESP_ERR_NOT_SUPPORTED) {
            file_manager_set_status("SD DISABLED", UI_COLOR_RED);
        } else if (error == ESP_ERR_NOT_FOUND) {
            file_manager_set_status("DIRECTORY NOT FOUND", UI_COLOR_RED);
        } else {
            file_manager_set_status("CARD NOT READY", UI_COLOR_ORANGE);
        }
        file_manager_update_breadcrumb();
        return;
    }

    file_manager_render_entries();
    char status[28];
    (void)snprintf(status, sizeof(status), "%u%s ITEMS",
                   (unsigned)s_entry_count, truncated ? "+" : "");
    file_manager_set_status(status, UI_COLOR_GREEN);
    file_manager_update_breadcrumb();
}

static void file_manager_load_nvs_namespaces(void)
{
    if (!s_nvs_access_unlocked || !storage_manager_nvs_is_unlocked()) {
        file_manager_clear_entries();
        file_manager_set_status("ADMIN LOCKED", UI_COLOR_ORANGE);
        return;
    }

    s_nvs_namespace[0] = '\0';
    file_manager_update_breadcrumb();
    file_manager_clear_entries();

    bool truncated = false;
    esp_err_t error = storage_manager_nvs_list_namespaces(
        s_entries, STORAGE_MANAGER_ENTRY_LIMIT, &s_entry_count, &truncated);
    if (error != ESP_OK) {
        file_manager_set_status("NVS UNAVAILABLE", UI_COLOR_RED);
        return;
    }

    storage_manager_nvs_stats_t stats = {0};
    if (storage_manager_nvs_get_stats(&stats) == ESP_OK) {
        char status[28];
        (void)snprintf(status, sizeof(status), "%u NS · %u/%u",
                       (unsigned)stats.namespace_count,
                       (unsigned)stats.used_entries,
                       (unsigned)stats.total_entries);
        file_manager_set_status(status, UI_COLOR_GREEN);
    } else {
        file_manager_set_status("NVS READY", UI_COLOR_GREEN);
    }
    file_manager_render_entries();
    file_manager_update_breadcrumb();
}

static void file_manager_load_nvs_keys(void)
{
    if (!s_nvs_access_unlocked || !storage_manager_nvs_is_unlocked()) {
        file_manager_clear_entries();
        file_manager_set_status("ADMIN LOCKED", UI_COLOR_ORANGE);
        return;
    }

    file_manager_update_breadcrumb();
    file_manager_clear_entries();

    bool truncated = false;
    esp_err_t error = storage_manager_nvs_list_keys(
        s_nvs_namespace, s_entries, STORAGE_MANAGER_ENTRY_LIMIT,
        &s_entry_count, &truncated);
    if (error != ESP_OK) {
        file_manager_set_status("NVS READ FAILED", UI_COLOR_RED);
        return;
    }

    char status[28];
    (void)snprintf(status, sizeof(status), "%u%s KEYS",
                   (unsigned)s_entry_count, truncated ? "+" : "");
    file_manager_set_status(status, UI_COLOR_GREEN);
    file_manager_render_entries();
}

static void file_manager_switch_source(file_manager_source_t source)
{
    file_manager_close_preview();
    if (source == FILE_MANAGER_SOURCE_SD) {
        storage_manager_nvs_lock();
        s_nvs_access_unlocked = false;
        s_nvs_namespace[0] = '\0';
        s_sd_path[0] = '\0';
        s_source = FILE_MANAGER_SOURCE_SD;
        file_manager_update_tabs();
        file_manager_load_sd_directory();
        return;
    }

    s_source = FILE_MANAGER_SOURCE_NVS;
    file_manager_update_tabs();
    if (!s_nvs_access_unlocked || !storage_manager_nvs_is_unlocked()) {
        file_manager_open_unlock_popup();
        return;
    }
    file_manager_load_nvs_namespaces();
}

static void file_manager_sd_tab_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        file_manager_switch_source(FILE_MANAGER_SOURCE_SD);
    }
}

static void file_manager_nvs_tab_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        file_manager_switch_source(FILE_MANAGER_SOURCE_NVS);
    }
}

static void file_manager_update_tabs(void)
{
    const bool sd_selected = s_source == FILE_MANAGER_SOURCE_SD;
    lv_obj_set_style_bg_color(s_sd_tab,
                              sd_selected ? ui_theme_get_color(UI_THEME_COLOR_ACCENT)
                                           : ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_nvs_tab,
                              !sd_selected ? ui_theme_get_color(UI_THEME_COLOR_ACCENT)
                                            : ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_MAIN);
}

static void file_manager_up_event_cb(lv_event_t *event)
{
    (void)event;
    if (s_source == FILE_MANAGER_SOURCE_SD) {
        if (s_sd_path[0] == '\0') {
            return;
        }
        char *slash = strrchr(s_sd_path, '/');
        if (slash != NULL) {
            *slash = '\0';
        } else {
            s_sd_path[0] = '\0';
        }
        file_manager_load_sd_directory();
        return;
    }

    if (s_nvs_namespace[0] != '\0') {
        s_nvs_namespace[0] = '\0';
        file_manager_load_nvs_namespaces();
    }
}

static void file_manager_close_unlock_popup(void)
{
    /* The keyboard is a sibling of the modal overlay on the display top
     * layer, so it must be deleted separately before closing the overlay. */
    if (s_unlock_keyboard != NULL) {
        lv_keyboard_set_textarea(s_unlock_keyboard, NULL);
        lv_obj_delete(s_unlock_keyboard);
        s_unlock_keyboard = NULL;
    }
    if (s_unlock_pending) {
        s_unlock_cancelled = true;
    }
    file_manager_close_overlay(&s_unlock_overlay);
    s_unlock_textarea = NULL;
    s_unlock_status_label = NULL;
    s_unlock_button = NULL;
}

static void file_manager_keyboard_event_cb(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_CANCEL || code == LV_EVENT_READY) {
        lv_keyboard_set_textarea(s_unlock_keyboard, NULL);
        lv_obj_set_hidden(s_unlock_keyboard, true);
    }
}

static void file_manager_textarea_event_cb(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if ((code == LV_EVENT_CLICKED || code == LV_EVENT_FOCUSED) &&
        s_unlock_keyboard != NULL && s_unlock_textarea != NULL) {
        lv_keyboard_set_textarea(s_unlock_keyboard, s_unlock_textarea);
        lv_obj_set_hidden(s_unlock_keyboard, false);
        lv_obj_move_foreground(s_unlock_keyboard);
    }
}

static void file_manager_unlock_result_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    if (s_unlock_local_lockout &&
        lv_tick_elaps(s_unlock_lockout_started) >= FILE_MANAGER_LOCKOUT_MS) {
        s_unlock_local_lockout = false;
        s_unlock_failed_attempts = 0U;
        if (s_unlock_button != NULL) {
            lv_obj_remove_state(s_unlock_button, LV_STATE_DISABLED);
        }
        if (s_unlock_status_label != NULL) {
            lv_label_set_text(s_unlock_status_label, "Enter administrator password.");
        }
    }

    if (!s_unlock_worker_done) {
        return;
    }

    s_unlock_worker_done = false;
    s_unlock_pending = false;
    const esp_err_t result = s_unlock_worker_result;
    if (s_unlock_worker_cancelled || s_unlock_cancelled) {
        s_unlock_worker_cancelled = false;
        storage_manager_nvs_lock();
        s_nvs_access_unlocked = false;
        return;
    }
    if (result == ESP_OK && storage_manager_nvs_is_unlocked()) {
        s_nvs_access_unlocked = true;
        s_unlock_failed_attempts = 0U;
        file_manager_close_unlock_popup();
        file_manager_load_nvs_namespaces();
        return;
    }

    s_unlock_failed_attempts++;
    if (s_unlock_status_label != NULL) {
        if (s_unlock_failed_attempts >= FILE_MANAGER_UNLOCK_ATTEMPTS) {
            s_unlock_local_lockout = true;
            s_unlock_lockout_started = lv_tick_get();
            lv_obj_add_state(s_unlock_button, LV_STATE_DISABLED);
            lv_label_set_text(s_unlock_status_label,
                              "Too many attempts. Wait 30 seconds.");
        } else {
            lv_label_set_text(s_unlock_status_label,
                              "Password incorrect or login locked. Try again.");
        }
    }
    if (s_unlock_button != NULL && !s_unlock_local_lockout) {
        lv_obj_remove_state(s_unlock_button, LV_STATE_DISABLED);
    }
}

static void file_manager_unlock_worker(void *argument)
{
    (void)argument;
    s_unlock_worker_result =
        storage_manager_nvs_unlock(s_unlock_password);
    memset(s_unlock_password, 0, sizeof(s_unlock_password));
    if (s_unlock_cancelled) {
        storage_manager_nvs_lock();
        s_unlock_worker_cancelled = true;
    }
    s_unlock_worker_done = true;
    vTaskDelete(NULL);
}

static void file_manager_unlock_submit_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        s_unlock_textarea == NULL || s_unlock_pending ||
        s_unlock_local_lockout) {
        return;
    }

    const char *password = lv_textarea_get_text(s_unlock_textarea);
    if (password == NULL || password[0] == '\0') {
        if (s_unlock_status_label != NULL) {
            lv_label_set_text(s_unlock_status_label, "Enter administrator password.");
        }
        return;
    }

    (void)strlcpy(s_unlock_password, password, sizeof(s_unlock_password));
    lv_textarea_set_text(s_unlock_textarea, "");
    lv_keyboard_set_textarea(s_unlock_keyboard, NULL);
    lv_obj_set_hidden(s_unlock_keyboard, true);
    s_unlock_pending = true;
    s_unlock_worker_done = false;
    s_unlock_cancelled = false;
    s_unlock_worker_cancelled = false;
    if (s_unlock_button != NULL) {
        lv_obj_add_state(s_unlock_button, LV_STATE_DISABLED);
    }
    if (s_unlock_status_label != NULL) {
        lv_label_set_text(s_unlock_status_label, "VERIFYING ADMIN ACCOUNT...");
    }

    BaseType_t created = xTaskCreate(file_manager_unlock_worker,
                                     "nvs_unlock", 4096U, NULL, 3U, NULL);
    if (created != pdPASS) {
        memset(s_unlock_password, 0, sizeof(s_unlock_password));
        s_unlock_pending = false;
        if (s_unlock_button != NULL) {
            lv_obj_remove_state(s_unlock_button, LV_STATE_DISABLED);
        }
        if (s_unlock_status_label != NULL) {
            lv_label_set_text(s_unlock_status_label, "Could not start verification task.");
        }
    }
}

static void file_manager_unlock_cancel_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED && !s_unlock_pending) {
        file_manager_close_unlock_popup();
        storage_manager_nvs_lock();
        s_nvs_access_unlocked = false;
        s_source = FILE_MANAGER_SOURCE_SD;
        file_manager_update_tabs();
        file_manager_load_sd_directory();
    }
}

static void file_manager_open_unlock_popup(void)
{
    if (s_unlock_pending) {
        return;
    }
    file_manager_close_unlock_popup();

    if (!web_auth_is_configured()) {
        file_manager_set_status("ADMIN ACCOUNT NOT SET UP", UI_COLOR_ORANGE);
        file_manager_show_preview(
            "Administrator required",
            "Set up the administrator account through the device web dashboard before unlocking NVS Flash.");
        s_source = FILE_MANAGER_SOURCE_SD;
        file_manager_update_tabs();
        return;
    }
    if (s_unlock_local_lockout &&
        lv_tick_elaps(s_unlock_lockout_started) < FILE_MANAGER_LOCKOUT_MS) {
        file_manager_set_status("NVS LOCKED · WAIT 30S", UI_COLOR_ORANGE);
        return;
    }

    lv_display_t *display = lv_display_get_default();
    if (display == NULL) {
        return;
    }
    lv_obj_t *top = lv_display_get_layer_top(display);
    s_unlock_overlay = lv_obj_create(top);
    lv_obj_set_size(s_unlock_overlay,
                    lv_display_get_horizontal_resolution(display),
                    lv_display_get_vertical_resolution(display));
    lv_obj_set_pos(s_unlock_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_unlock_overlay, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_unlock_overlay, LV_OPA_60, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_unlock_overlay, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_unlock_overlay, 0, LV_PART_MAIN);
    lv_obj_add_event_cb(s_unlock_overlay, file_manager_overlay_event_cb,
                        LV_EVENT_CLICKED, NULL);

    /* Preserve the original full-size centered unlock window. The
     * independent display-top-layer keyboard intentionally overlays the
     * lower portion, including the status and action area, just like the
     * Wi-Fi configuration keyboard overlays the page beneath it. */
    lv_obj_t *dialog = lv_obj_create(s_unlock_overlay);
    lv_obj_set_size(dialog, 302, 228);
    lv_obj_center(dialog);
    lv_obj_set_style_bg_color(dialog, ui_theme_get_color(UI_THEME_COLOR_PANEL),
                               LV_PART_MAIN);
    lv_obj_set_style_bg_opa(dialog, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(dialog, ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_width(dialog, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(dialog, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dialog, 6, LV_PART_MAIN);
    lv_obj_set_scrollable(dialog, false);

    lv_obj_t *title = lv_label_create(dialog);
    lv_label_set_text(title, LV_SYMBOL_EYE_CLOSE " ADMINISTRATOR UNLOCK");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_12, LV_PART_MAIN);
    lv_obj_set_style_text_color(title, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                 LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    s_unlock_textarea = lv_textarea_create(dialog);
    lv_obj_set_size(s_unlock_textarea, 280, 28);
    lv_obj_set_pos(s_unlock_textarea, 2, 24);
    lv_textarea_set_one_line(s_unlock_textarea, true);
    lv_textarea_set_password_mode(s_unlock_textarea, true);
    lv_textarea_set_max_length(s_unlock_textarea, 128U);
    lv_textarea_set_placeholder_text(s_unlock_textarea, "Administrator password");
    lv_obj_add_event_cb(s_unlock_textarea, file_manager_textarea_event_cb,
                        LV_EVENT_ALL, NULL);

    s_unlock_status_label = lv_label_create(dialog);
    lv_label_set_text(s_unlock_status_label, "Enter administrator password.");
    lv_obj_set_width(s_unlock_status_label, 280);
    lv_label_set_long_mode(s_unlock_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_unlock_status_label, &lv_font_montserrat_8,
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_unlock_status_label,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_align(s_unlock_status_label, LV_ALIGN_BOTTOM_LEFT, 0, -27);

    lv_obj_t *cancel = file_manager_create_button(
        dialog, LV_SYMBOL_CLOSE " CANCEL",
        file_manager_unlock_cancel_event_cb, NULL);
    lv_obj_set_size(cancel, 88, 22);
    lv_obj_align(cancel, LV_ALIGN_BOTTOM_LEFT, 24, 0);

    s_unlock_button = file_manager_create_button(
        dialog, LV_SYMBOL_OK " UNLOCK",
        file_manager_unlock_submit_event_cb, NULL);
    lv_obj_set_size(s_unlock_button, 88, 22);
    lv_obj_align(s_unlock_button, LV_ALIGN_BOTTOM_RIGHT, -24, 0);

    if (s_unlock_local_lockout) {
        lv_obj_add_state(s_unlock_button, LV_STATE_DISABLED);
        lv_label_set_text(s_unlock_status_label,
                          "Too many attempts. Wait 30 seconds.");
    }

    /* Use the same independent display-top-layer parent as WI-FI STA
     * CONFIG. The keyboard is a sibling of the modal overlay, not a child
     * of the compact dialog, so neither the dialog frame nor its clipping
     * can constrain the keyboard. */
    s_unlock_keyboard = lv_keyboard_create(top);
    lv_obj_set_size(s_unlock_keyboard, lv_pct(100), lv_pct(50));
    lv_obj_align(s_unlock_keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_hidden(s_unlock_keyboard, true);
    lv_keyboard_set_mode(s_unlock_keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(s_unlock_keyboard, true);
    lv_keyboard_set_textarea(s_unlock_keyboard, s_unlock_textarea);

    lv_obj_set_style_bg_color(s_unlock_keyboard,
                              ui_theme_get_color(UI_THEME_COLOR_PANEL),
                              LV_PART_MAIN);
    lv_obj_set_style_text_color(s_unlock_keyboard,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_set_style_border_color(s_unlock_keyboard,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_unlock_keyboard,
                              ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_ITEMS);
    lv_obj_set_style_text_color(s_unlock_keyboard,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_ITEMS);
    lv_obj_set_style_border_color(s_unlock_keyboard,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_ITEMS);
    lv_obj_add_event_cb(s_unlock_keyboard, file_manager_keyboard_event_cb,
                        LV_EVENT_ALL, NULL);
    lv_obj_move_foreground(s_unlock_keyboard);
}

static void file_manager_lock_nvs_internal(void)
{
    file_manager_close_unlock_popup();
    file_manager_close_preview();
    storage_manager_nvs_lock();
    s_nvs_access_unlocked = false;
    s_nvs_namespace[0] = '\0';
    memset(s_entries, 0, sizeof(s_entries));
    s_entry_count = 0U;
    s_source = FILE_MANAGER_SOURCE_SD;
    file_manager_clear_entries();
}

lv_obj_t *file_manager_screen_create(lv_obj_t *parent)
{
    if (parent == NULL) {
        return NULL;
    }

    s_page = ui_page_create(parent);
    if (s_page == NULL) {
        return NULL;
    }

    ui_page_add_header(s_page, "File Manager",
                       "Browse SD Card and protected NVS Flash",
                       UI_DEVICE_SOURCE_SD_CARD);
    /* NVS is always available; the administrator lock protects its contents. */
    ui_page_set_device_status(UI_DEVICE_SOURCE_NVS_FLASH,
                              UI_DEVICE_STATUS_GREEN);
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_SD_CARD,
        storage_manager_sd_is_mounted()
            ? UI_DEVICE_STATUS_GREEN : UI_DEVICE_STATUS_RED);

    lv_obj_t *source_bar = lv_obj_create(s_page);
    lv_obj_set_size(source_bar, lv_pct(100), 25);
    lv_obj_set_style_bg_opa(source_bar, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(source_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(source_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(source_bar, 5, LV_PART_MAIN);
    lv_obj_set_flex_flow(source_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(source_bar, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(source_bar, false);

    s_sd_tab = file_manager_create_button(
        source_bar, LV_SYMBOL_SD_CARD " SD CARD",
        file_manager_sd_tab_event_cb, NULL);
    lv_obj_set_size(s_sd_tab, lv_pct(49), 25);

    s_nvs_tab = file_manager_create_button(
        source_bar, LV_SYMBOL_FLASH " NVS FLASH",
        file_manager_nvs_tab_event_cb, NULL);
    lv_obj_set_size(s_nvs_tab, lv_pct(49), 25);

    lv_obj_t *location_bar = lv_obj_create(s_page);
    lv_obj_set_size(location_bar, lv_pct(100), 22);
    lv_obj_set_style_bg_opa(location_bar, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(location_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(location_bar, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(location_bar, false);

    s_breadcrumb_label = lv_label_create(location_bar);
    ui_language_mark_dynamic_label(s_breadcrumb_label);
    lv_obj_set_width(s_breadcrumb_label, 176);
    lv_label_set_long_mode(s_breadcrumb_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_breadcrumb_label, &lv_font_montserrat_10,
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_breadcrumb_label,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_align(s_breadcrumb_label, LV_ALIGN_LEFT_MID, 0, 0);

    s_status_label = lv_label_create(location_bar);
    ui_language_mark_dynamic_label(s_status_label);
    lv_obj_set_width(s_status_label, 60);
    lv_label_set_long_mode(s_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_status_label, &lv_font_montserrat_8,
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_status_label,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_set_style_text_align(s_status_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(s_status_label, LV_ALIGN_RIGHT_MID, -28, 0);

    s_up_button = file_manager_create_button(
        location_bar, LV_SYMBOL_UP, file_manager_up_event_cb, NULL);
    lv_obj_set_size(s_up_button, 24, 20);
    lv_obj_align(s_up_button, LV_ALIGN_RIGHT_MID, 0, 0);

    s_entries_container = lv_obj_create(s_page);
    lv_obj_set_size(s_entries_container, lv_pct(100), 96);
    lv_obj_set_style_bg_opa(s_entries_container, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_entries_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_entries_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_entries_container, 3, LV_PART_MAIN);
    lv_obj_set_flex_flow(s_entries_container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_entries_container, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_entries_container, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_scrollable(s_entries_container, true);

    if (s_unlock_timer == NULL) {
        s_unlock_timer = lv_timer_create(file_manager_unlock_result_timer_cb,
                                         100, NULL);
    }

    s_source = FILE_MANAGER_SOURCE_SD;
    s_sd_path[0] = '\0';
    s_nvs_namespace[0] = '\0';
    s_nvs_access_unlocked = false;
    storage_manager_nvs_lock();
    file_manager_update_tabs();
    file_manager_update_breadcrumb();
    file_manager_set_status("OPEN TO BROWSE", UI_COLOR_MUTED);
    return s_page;
}

void file_manager_screen_refresh(void)
{
    if (s_page == NULL) {
        return;
    }
    if (s_source == FILE_MANAGER_SOURCE_NVS &&
        s_nvs_access_unlocked && storage_manager_nvs_is_unlocked()) {
        if (s_nvs_namespace[0] == '\0') {
            file_manager_load_nvs_namespaces();
        } else {
            file_manager_load_nvs_keys();
        }
    } else {
        s_source = FILE_MANAGER_SOURCE_SD;
        file_manager_update_tabs();
        file_manager_load_sd_directory();
    }
}

void file_manager_screen_lock_nvs(void)
{
    file_manager_lock_nvs_internal();
    if (s_page != NULL) {
        file_manager_update_tabs();
        file_manager_update_breadcrumb();
        file_manager_set_status("NVS LOCKED", UI_COLOR_MUTED);
    }
}

void file_manager_screen_set_entries(const lvgl_master_file_entry_t *entries,
                                     size_t count)
{
    if (s_page == NULL || s_source != FILE_MANAGER_SOURCE_SD) {
        return;
    }
    file_manager_clear_entries();
    s_entry_count = 0U;
    if (entries == NULL || count == 0U) {
        file_manager_set_status("NO FILE ENTRIES", UI_COLOR_MUTED);
        return;
    }

    const size_t bounded_count =
        count > STORAGE_MANAGER_ENTRY_LIMIT ? STORAGE_MANAGER_ENTRY_LIMIT : count;
    for (size_t index = 0U; index < bounded_count; ++index) {
        storage_manager_entry_t *entry = &s_entries[index];
        memset(entry, 0, sizeof(*entry));
        if (entries[index].name != NULL) {
            (void)strlcpy(entry->name, entries[index].name, sizeof(entry->name));
        }
        entry->type = entries[index].is_directory
                          ? STORAGE_ENTRY_SD_DIRECTORY
                          : STORAGE_ENTRY_SD_FILE;
        entry->size_bytes = entries[index].size_bytes;
    }
    s_entry_count = bounded_count;
    file_manager_render_entries();
}
