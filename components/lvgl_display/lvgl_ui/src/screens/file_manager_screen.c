#include "screens/file_manager_screen.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_language.h"
#include "widgets/ui_components.h"
#include "widgets/ui_theme.h"

#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "storage_manager.h"
#include "web_auth.h"
#include "project_config.h"

#define FILE_MANAGER_ROW_HEIGHT       28
#define FILE_MANAGER_UNLOCK_ATTEMPTS  5U
#define FILE_MANAGER_LOCKOUT_MS      30000U
#define FILE_MANAGER_PREVIEW_SIZE    512U
#define FILE_MANAGER_UNLOCK_TASK_STACK_SIZE 4096U

/* The PIN-verification worker only hashes the already-loaded credential and
 * updates RAM-only unlock state, so its stack can safely reside in PSRAM. */
#if defined(CONFIG_SPIRAM) && CONFIG_SPIRAM && \
    defined(CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM) && \
    CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM && \
    defined(CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION) && \
    CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION
#define FILE_MANAGER_UNLOCK_PSRAM_STACK_SUPPORTED 1
#else
#define FILE_MANAGER_UNLOCK_PSRAM_STACK_SUPPORTED 0
#endif

/* NVS PIN dialog eye placement is relative to the full-width PIN field. */
#define FILE_MANAGER_UNLOCK_EYE_ALIGN       LV_ALIGN_RIGHT_MID
#define FILE_MANAGER_UNLOCK_EYE_OFFSET_X   (-5)
#define FILE_MANAGER_UNLOCK_EYE_OFFSET_Y   (0)

/* QEMU has no web-auth service or physical Owner account. Keep a fixed test
 * credential available only in QEMU builds so the protected NVS viewer can
 * still be exercised without weakening actual-device authentication. */
#if defined(CONFIG_DISPLAY_PORT_BACKEND_QEMU) && CONFIG_DISPLAY_PORT_BACKEND_QEMU
#define FILE_MANAGER_QEMU_NVS_TEST_MODE 1
#define FILE_MANAGER_QEMU_NVS_TEST_PIN  "123456"
#else
#define FILE_MANAGER_QEMU_NVS_TEST_MODE 0
#endif

typedef enum {
    FILE_MANAGER_SOURCE_SD = 0,
    FILE_MANAGER_SOURCE_FLASH,
    FILE_MANAGER_SOURCE_NVS
} file_manager_source_t;

static lv_obj_t *s_page;
static lv_obj_t *s_browser_area;
static lv_obj_t *s_sd_tab;
static lv_obj_t *s_flash_tab;
static lv_obj_t *s_nvs_tab;
static lv_obj_t *s_breadcrumb_label;
static lv_obj_t *s_status_label;
static lv_obj_t *s_entries_container;
static lv_obj_t *s_unlock_overlay;
static lv_obj_t *s_unlock_textarea;
static lv_obj_t *s_unlock_keypad;
static lv_obj_t *s_unlock_status_label;
static lv_obj_t *s_unlock_button;
static lv_obj_t *s_unlock_cancel_button;
static lv_obj_t *s_unlock_eye_button;
static lv_obj_t *s_unlock_spinner;
static lv_obj_t *s_preview_overlay;
static lv_timer_t *s_unlock_timer;

static file_manager_source_t s_source = FILE_MANAGER_SOURCE_SD;
static char s_sd_path[STORAGE_MANAGER_FLASH_PATH_MAX];
static char s_nvs_namespace[NVS_NS_NAME_MAX_SIZE];
static EXT_RAM_BSS_ATTR storage_manager_entry_t s_entries[STORAGE_MANAGER_ENTRY_LIMIT];
static size_t s_entry_count;
static bool s_nvs_access_unlocked;
static bool s_unlock_pending;
static bool s_unlock_pin_visible;
static TaskHandle_t s_unlock_worker_task;
static bool s_unlock_worker_uses_psram_stack;
static volatile bool s_unlock_cancelled;
static volatile bool s_unlock_worker_cancelled;
static volatile bool s_unlock_worker_done;
static volatile esp_err_t s_unlock_worker_result = ESP_FAIL;
static char s_unlock_pin[WEB_AUTH_NVS_PIN_LENGTH + 1U];
static unsigned s_unlock_failed_attempts;
static bool s_unlock_local_lockout;
static uint32_t s_unlock_lockout_started;
static bool s_browser_scroll_locked;

static void file_manager_load_directory(void);
static void file_manager_load_nvs_namespaces(void);
static void file_manager_load_nvs_keys(void);
static void file_manager_entry_event_cb(lv_event_t *event);
static void file_manager_up_event_cb(lv_event_t *event);
static void file_manager_preview_close_event_cb(lv_event_t *event);
static void file_manager_update_tabs(void);
static void file_manager_open_unlock_popup(void);
static void file_manager_unlock_cancel_event_cb(lv_event_t *event);
static void file_manager_close_unlock_popup(void);
static void file_manager_close_preview(void);
static void file_manager_unlock_release_worker_task(void);
static void file_manager_scroll_to_browser(void);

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

static void file_manager_scroll_to_browser(void)
{
    if (s_page == NULL || s_browser_area == NULL) {
        return;
    }

    /* The page has two snap points: its header and the storage browser.
     * Snapping the browser area to START keeps the three source buttons at
     * the top while the entries list uses the remaining viewport. */
    lv_obj_update_layout(s_page);
    lv_obj_scroll_to_view(s_browser_area, LV_ANIM_ON);
}

static void file_manager_page_scroll_end_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_SCROLL_END ||
        s_page == NULL || s_browser_scroll_locked) {
        return;
    }

    /* Once the header has scrolled out of view, keep the File Lists browser
     * in its expanded position. file_manager_screen_refresh() re-enables
     * page scrolling when the user leaves and later re-enters this screen. */
    if (lv_obj_get_scroll_y(s_page) > 10) {
        s_browser_scroll_locked = true;
        lv_obj_set_scroll_dir(s_page, LV_DIR_NONE);
    }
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

    char breadcrumb[STORAGE_MANAGER_FLASH_PATH_MAX + NVS_NS_NAME_MAX_SIZE + 24U];
    if (s_source == FILE_MANAGER_SOURCE_SD || s_source == FILE_MANAGER_SOURCE_FLASH) {
        const char *symbol = s_source == FILE_MANAGER_SOURCE_FLASH
                                 ? LV_SYMBOL_DRIVE "  INTERNAL FLASH"
                                 : LV_SYMBOL_SD_CARD "  SD CARD";
        if (s_sd_path[0] == '\0') {
            (void)snprintf(breadcrumb, sizeof(breadcrumb), "%s /", symbol);
        } else {
            (void)snprintf(breadcrumb, sizeof(breadcrumb), "%s /%s", symbol, s_sd_path);
        }
        lv_label_set_text(s_breadcrumb_label, breadcrumb);
    } else {
        if (s_nvs_namespace[0] == '\0') {
            (void)snprintf(breadcrumb, sizeof(breadcrumb),
                           LV_SYMBOL_FLASH "  NVS /");
        } else {
            (void)snprintf(breadcrumb, sizeof(breadcrumb),
                           LV_SYMBOL_FLASH "  NVS /%s", s_nvs_namespace);
        }
        lv_label_set_text(s_breadcrumb_label, breadcrumb);
    }
}

static lv_obj_t *file_manager_create_button(lv_obj_t *parent,
                                            const char *text,
                                            lv_event_cb_t callback,
                                            void *user_data,
                                            uint32_t semantic_color)
{
    lv_obj_t *button = ui_button_create_cancelable(parent);
    if (button == NULL) return NULL;

    if (semantic_color != 0U) {
        ui_button_set_semantic_color(button, semantic_color);
    } else {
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
    }

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    if (semantic_color == 0U) {
        lv_obj_set_style_text_color(label, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                    LV_PART_MAIN);
    }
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
    const bool can_go_parent =
        ((s_source == FILE_MANAGER_SOURCE_SD ||
          s_source == FILE_MANAGER_SOURCE_FLASH) && s_sd_path[0] != '\0') ||
        (s_source == FILE_MANAGER_SOURCE_NVS && s_nvs_namespace[0] != '\0');

    if (can_go_parent) {
        lv_obj_t *parent_row = lv_obj_create(s_entries_container);
        lv_obj_set_size(parent_row, lv_pct(100), FILE_MANAGER_ROW_HEIGHT);
        lv_obj_set_style_bg_opa(parent_row, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_bg_color(parent_row,
                                  ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                  LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(parent_row, LV_OPA_10,
                                LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_border_width(parent_row, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(parent_row, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(parent_row, 0, LV_PART_MAIN);
        lv_obj_set_scrollable(parent_row, false);
        lv_obj_set_clickable(parent_row, true);
        lv_obj_set_scroll_chain_ver(parent_row, true);
        lv_obj_add_event_cb(parent_row, file_manager_up_event_cb,
                            LV_EVENT_CLICKED, NULL);

        lv_obj_t *parent_icon = lv_label_create(parent_row);
        lv_label_set_text(parent_icon, LV_SYMBOL_DIRECTORY);
        lv_obj_set_style_text_font(parent_icon, UI_FONT_REGULAR(12),
                                   LV_PART_MAIN);
        lv_obj_set_style_text_color(parent_icon,
                                    ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                    LV_PART_MAIN);
        lv_obj_align(parent_icon, LV_ALIGN_LEFT_MID, 1, 0);

        lv_obj_t *parent_name = lv_label_create(parent_row);
        lv_label_set_text(parent_name, "..");
        lv_obj_set_style_text_font(parent_name, UI_FONT_REGULAR(10),
                                   LV_PART_MAIN);
        lv_obj_set_style_text_color(parent_name,
                                    ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                    LV_PART_MAIN);
        lv_obj_align(parent_name, LV_ALIGN_LEFT_MID, 20, 0);

        lv_obj_t *parent_meta = lv_label_create(parent_row);
        lv_label_set_text(parent_meta, "PARENT");
        lv_obj_set_style_text_font(parent_meta, UI_FONT_REGULAR(8),
                                   LV_PART_MAIN);
        lv_obj_set_style_text_color(parent_meta,
                                    ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                    LV_PART_MAIN);
        lv_obj_align(parent_meta, LV_ALIGN_RIGHT_MID, -2, 0);

        lv_obj_t *parent_divider = lv_obj_create(parent_row);
        lv_obj_set_size(parent_divider, lv_pct(100), 1);
        lv_obj_align(parent_divider, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_set_style_bg_color(parent_divider,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
        lv_obj_set_style_bg_opa(parent_divider, LV_OPA_50, LV_PART_MAIN);
        lv_obj_set_style_border_width(parent_divider, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(parent_divider, 0, LV_PART_MAIN);
        lv_obj_set_scrollable(parent_divider, false);
        lv_obj_set_clickable(parent_divider, false);
    }

    if (s_entry_count == 0U) {
        lv_obj_t *empty = lv_label_create(s_entries_container);
        lv_label_set_text(empty, "This location is empty.");
        lv_obj_set_style_text_font(empty, UI_FONT_REGULAR(10), LV_PART_MAIN);
        lv_obj_set_style_text_color(empty,
                                    ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                    LV_PART_MAIN);
        return;
    }

    for (size_t index = 0U; index < s_entry_count; ++index) {
        const storage_manager_entry_t *entry = &s_entries[index];

        /* Match the web File Lists table: a clean clickable row with a quiet
         * bottom divider, rather than a separate card/button per entry. */
        lv_obj_t *row = lv_obj_create(s_entries_container);
        lv_obj_set_size(row, lv_pct(100), FILE_MANAGER_ROW_HEIGHT);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_bg_color(row, ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                  LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_10,
                                LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(row, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
        lv_obj_set_scrollable(row, false);
        lv_obj_set_clickable(row, true);
        lv_obj_set_scroll_chain_ver(row, true);
        lv_obj_add_event_cb(row, file_manager_entry_event_cb,
                            LV_EVENT_CLICKED, (void *)(intptr_t)index);

        const bool is_directory =
            entry->type == STORAGE_ENTRY_SD_DIRECTORY ||
            entry->type == STORAGE_ENTRY_FLASH_DIRECTORY ||
            entry->type == STORAGE_ENTRY_NVS_NAMESPACE;
        const char *symbol = is_directory ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_FILE;

        lv_obj_t *icon = lv_label_create(row);
        lv_label_set_text(icon, symbol);
        lv_obj_set_style_text_font(icon, &lv_font_montserrat_12, LV_PART_MAIN);
        lv_obj_set_style_text_color(icon, ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                    LV_PART_MAIN);
        lv_obj_align(icon, LV_ALIGN_LEFT_MID, 1, 0);

        lv_obj_t *name = lv_label_create(row);
        ui_language_mark_dynamic_label(name);
        lv_label_set_text(name, entry->name);
        lv_obj_set_width(name, lv_pct(65));
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_font(name, UI_FONT_REGULAR(10), LV_PART_MAIN);
        lv_obj_set_style_text_color(name, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                    LV_PART_MAIN);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 20, 0);

        char detail[32];
        if (entry->type == STORAGE_ENTRY_NVS_KEY) {
            (void)snprintf(detail, sizeof(detail), "%s",
                           storage_manager_nvs_type_name(entry->nvs_type));
        } else if (entry->type == STORAGE_ENTRY_NVS_NAMESPACE) {
            (void)snprintf(detail, sizeof(detail), "NAMESPACE");
        } else if (entry->type == STORAGE_ENTRY_SD_DIRECTORY ||
                   entry->type == STORAGE_ENTRY_FLASH_DIRECTORY) {
            (void)snprintf(detail, sizeof(detail), "FOLDER");
        } else if (entry->type == STORAGE_ENTRY_SD_FILE ||
                   entry->type == STORAGE_ENTRY_FLASH_FILE) {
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
        lv_obj_set_width(meta, lv_pct(29));
        lv_label_set_long_mode(meta, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(meta, UI_FONT_REGULAR(8), LV_PART_MAIN);
        lv_obj_set_style_text_color(meta, ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                    LV_PART_MAIN);
        lv_obj_set_style_text_align(meta, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
        lv_obj_align(meta, LV_ALIGN_RIGHT_MID, -2, 0);

        lv_obj_t *divider = lv_obj_create(row);
        lv_obj_set_size(divider, lv_pct(100), 1);
        lv_obj_align(divider, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_set_style_bg_color(divider, ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
        lv_obj_set_style_bg_opa(divider, LV_OPA_50, LV_PART_MAIN);
        lv_obj_set_style_border_width(divider, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(divider, 0, LV_PART_MAIN);
        lv_obj_set_scrollable(divider, false);
        lv_obj_set_clickable(divider, false);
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
    lv_obj_set_style_text_font(heading, UI_FONT_SEMIBOLD(12), LV_PART_MAIN);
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
    lv_obj_set_style_text_font(text, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(text, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);

    lv_obj_t *close = file_manager_create_button(
        dialog, "CLOSE", file_manager_preview_close_event_cb, NULL, UI_COLOR_RED);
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
    if (s_source == FILE_MANAGER_SOURCE_SD || s_source == FILE_MANAGER_SOURCE_FLASH) {
        const bool flash_source = s_source == FILE_MANAGER_SOURCE_FLASH;
        const bool directory_entry = flash_source
            ? entry->type == STORAGE_ENTRY_FLASH_DIRECTORY
            : entry->type == STORAGE_ENTRY_SD_DIRECTORY;
        if (directory_entry) {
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
            file_manager_load_directory();
            return;
        }

        char preview[FILE_MANAGER_PREVIEW_SIZE] = {0};
        uint64_t file_size = 0U;
        char relative_path[STORAGE_MANAGER_FLASH_PATH_MAX] = {0};
        const int path_length = snprintf(
            relative_path, sizeof(relative_path), "%s%s%s",
            s_sd_path, s_sd_path[0] == '\0' ? "" : "/",
            entry->name);
        if (path_length < 0 || (size_t)path_length >= sizeof(relative_path)) {
            file_manager_set_status("File path is too long.", UI_COLOR_RED);
            return;
        }

        const esp_err_t error = flash_source
            ? storage_manager_flash_read_preview(relative_path, preview,
                                                 sizeof(preview), &file_size)
            : storage_manager_sd_read_preview(relative_path, preview,
                                              sizeof(preview), &file_size);
        if (error == ESP_ERR_INVALID_SIZE) {
            char message[112];
            (void)snprintf(
                message, sizeof(message),
                "Preview is limited to 64 KiB. This file is %llu bytes; download it from the web dashboard.",
                (unsigned long long)file_size);
            file_manager_show_preview("Preview size limit", message);
            return;
        }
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
        file_manager_set_status("NVS is locked. Unlock with the Owner account.",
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
        (void)snprintf(heading, sizeof(heading), "%s - %s - %llu B",
                       entry->name, storage_manager_nvs_type_name(type),
                       (unsigned long long)stored_size);
        file_manager_show_preview(heading, value);
        memset(value, 0, sizeof(value));
    }
}

static void file_manager_load_directory(void)
{
    const bool flash_source = s_source == FILE_MANAGER_SOURCE_FLASH;
    file_manager_update_breadcrumb();
    file_manager_clear_entries();

    bool truncated = false;
    esp_err_t error = flash_source
        ? storage_manager_flash_list(s_sd_path, s_entries,
                                     STORAGE_MANAGER_ENTRY_LIMIT,
                                     &s_entry_count, &truncated)
        : storage_manager_sd_list(s_sd_path, s_entries,
                                  STORAGE_MANAGER_ENTRY_LIMIT,
                                  &s_entry_count, &truncated);
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_SD_CARD,
        storage_manager_sd_is_mounted()
            ? UI_DEVICE_STATUS_GREEN : UI_DEVICE_STATUS_RED);
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_LITTLEFS,
        !storage_manager_flash_is_mounted() ? UI_DEVICE_STATUS_RED
                                            : UI_DEVICE_STATUS_GREEN);
    ui_page_set_device_status(UI_DEVICE_SOURCE_NVS_FLASH,
                              UI_DEVICE_STATUS_GREEN);
    if (error != ESP_OK) {
        if (flash_source) {
            file_manager_set_status(error == ESP_ERR_INVALID_STATE
                                        ? "LITTLEFS NOT MOUNTED"
                                        : "FLASH UNAVAILABLE",
                                    UI_COLOR_ORANGE);
        } else if (error == ESP_ERR_NOT_SUPPORTED) {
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
        (void)snprintf(status, sizeof(status), "%u NS - %u/%u",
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
    file_manager_scroll_to_browser();
    if (source == FILE_MANAGER_SOURCE_SD || source == FILE_MANAGER_SOURCE_FLASH) {
        storage_manager_nvs_lock();
        s_nvs_access_unlocked = false;
        s_nvs_namespace[0] = '\0';
        s_sd_path[0] = '\0';
        s_source = source;
        file_manager_update_tabs();
        file_manager_load_directory();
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

static void file_manager_flash_tab_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        file_manager_switch_source(FILE_MANAGER_SOURCE_FLASH);
    }
}

static void file_manager_nvs_tab_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        file_manager_switch_source(FILE_MANAGER_SOURCE_NVS);
    }
}

static void file_manager_update_tab_style(lv_obj_t *button, bool selected)
{
    if (button == NULL) return;

    /* The selected source uses the regular theme accent, with a contrasting
     * card-colored label in both light and dark palettes. */
    const lv_color_t background = ui_theme_get_color(
        selected ? UI_THEME_COLOR_ACCENT : UI_THEME_COLOR_CARD);
    const lv_color_t foreground = ui_theme_get_color(
        selected ? UI_THEME_COLOR_CARD : UI_THEME_COLOR_TEXT);
    const lv_color_t border = ui_theme_get_color(
        selected ? UI_THEME_COLOR_ACCENT : UI_THEME_COLOR_BORDER);

    lv_obj_set_style_bg_color(button, background, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(button, border, LV_PART_MAIN);
    lv_obj_set_style_bg_color(button, background,
                              LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER,
                            LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_border_color(button, border,
                                  LV_PART_MAIN | LV_STATE_PRESSED);

    lv_obj_t *label = lv_obj_get_child(button, 0);
    if (label != NULL) {
        lv_obj_set_style_text_color(label, foreground, LV_PART_MAIN);
    }
}

static void file_manager_update_tabs(void)
{
    file_manager_update_tab_style(
        s_sd_tab, s_source == FILE_MANAGER_SOURCE_SD);
    file_manager_update_tab_style(
        s_flash_tab, s_source == FILE_MANAGER_SOURCE_FLASH);
    file_manager_update_tab_style(
        s_nvs_tab, s_source == FILE_MANAGER_SOURCE_NVS);
}

static void file_manager_up_event_cb(lv_event_t *event)
{
    (void)event;
    if (s_source == FILE_MANAGER_SOURCE_SD || s_source == FILE_MANAGER_SOURCE_FLASH) {
        if (s_sd_path[0] == '\0') {
            return;
        }
        char *slash = strrchr(s_sd_path, '/');
        if (slash != NULL) {
            *slash = '\0';
        } else {
            s_sd_path[0] = '\0';
        }
        file_manager_load_directory();
        return;
    }

    if (s_nvs_namespace[0] != '\0') {
        s_nvs_namespace[0] = '\0';
        file_manager_load_nvs_namespaces();
    }
}

static void file_manager_close_unlock_popup(void)
{
    if (s_unlock_pending) {
        s_unlock_cancelled = true;
    }
    file_manager_close_overlay(&s_unlock_overlay);
    s_unlock_textarea = NULL;
    s_unlock_keypad = NULL;
    s_unlock_status_label = NULL;
    s_unlock_button = NULL;
    s_unlock_cancel_button = NULL;
    s_unlock_eye_button = NULL;
    s_unlock_spinner = NULL;
    s_unlock_pin_visible = false;
}

static void file_manager_keypad_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED ||
        s_unlock_textarea == NULL || s_unlock_pending ||
        s_unlock_local_lockout) {
        return;
    }

    lv_obj_t *keypad = lv_event_get_target_obj(event);
    const uint32_t button_id =
        lv_buttonmatrix_get_selected_button(keypad);
    if (button_id == LV_BUTTONMATRIX_BUTTON_NONE) return;

    const char *key = lv_buttonmatrix_get_button_text(keypad, button_id);
    if (key == NULL) return;

    if (strcmp(key, "DEL") == 0) {
        lv_textarea_delete_char(s_unlock_textarea);
    } else if (strcmp(key, "CLR") == 0) {
        lv_textarea_set_text(s_unlock_textarea, "");
    } else if (key[0] >= '0' && key[0] <= '9' && key[1] == '\0' &&
               strlen(lv_textarea_get_text(s_unlock_textarea)) <
                   WEB_AUTH_NVS_PIN_LENGTH) {
        lv_textarea_add_text(s_unlock_textarea, key);
    }
}

static void file_manager_unlock_eye_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        s_unlock_textarea == NULL || s_unlock_eye_button == NULL ||
        s_unlock_pending) {
        return;
    }

    s_unlock_pin_visible = !s_unlock_pin_visible;
    lv_textarea_set_password_mode(s_unlock_textarea, !s_unlock_pin_visible);
    lv_obj_t *label = lv_obj_get_child(s_unlock_eye_button, 0);
    if (label != NULL) {
        lv_label_set_text(label, s_unlock_pin_visible
                                   ? LV_SYMBOL_EYE_CLOSE
                                   : LV_SYMBOL_EYE_OPEN);
    }
}

static void file_manager_unlock_set_verifying(bool verifying)
{
    if (s_unlock_eye_button != NULL) {
        lv_obj_set_hidden(s_unlock_eye_button, verifying);
    }
    if (s_unlock_spinner != NULL) {
        lv_obj_set_hidden(s_unlock_spinner, !verifying);
    }
    if (s_unlock_keypad != NULL) {
        if (verifying || s_unlock_local_lockout) {
            lv_obj_add_state(s_unlock_keypad, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_unlock_keypad, LV_STATE_DISABLED);
        }
    }
    if (s_unlock_button != NULL) {
        if (verifying || s_unlock_local_lockout) {
            lv_obj_add_state(s_unlock_button, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_unlock_button, LV_STATE_DISABLED);
        }
    }
    if (s_unlock_cancel_button != NULL) {
        if (verifying) {
            lv_obj_add_state(s_unlock_cancel_button, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_unlock_cancel_button, LV_STATE_DISABLED);
        }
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
            lv_label_set_text(s_unlock_status_label, "Enter the six-digit NVS PIN.");
        }
        file_manager_unlock_set_verifying(false);
    }

    if (!s_unlock_worker_done) {
        return;
    }

    s_unlock_worker_done = false;
    file_manager_unlock_release_worker_task();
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
    if (s_unlock_textarea != NULL) {
        lv_textarea_set_text(s_unlock_textarea, "");
        lv_textarea_set_password_mode(s_unlock_textarea, true);
    }
    s_unlock_pin_visible = false;
    if (s_unlock_eye_button != NULL) {
        lv_obj_t *eye_label = lv_obj_get_child(s_unlock_eye_button, 0);
        if (eye_label != NULL) lv_label_set_text(eye_label, LV_SYMBOL_EYE_OPEN);
    }
    if (s_unlock_failed_attempts >= FILE_MANAGER_UNLOCK_ATTEMPTS) {
        s_unlock_local_lockout = true;
        s_unlock_lockout_started = lv_tick_get();
    }
    file_manager_unlock_set_verifying(false);
    if (s_unlock_status_label != NULL) {
        lv_label_set_text(s_unlock_status_label,
                          s_unlock_local_lockout
                              ? "Too many attempts. Wait 30 seconds."
                              : "Incorrect PIN. Try again.");
    }
}

static void file_manager_unlock_worker(void *argument)
{
    (void)argument;
#if FILE_MANAGER_QEMU_NVS_TEST_MODE
    const bool pin_verified =
        s_unlock_pin[0] != '\0' &&
        strcmp(s_unlock_pin, FILE_MANAGER_QEMU_NVS_TEST_PIN) == 0;
#else
    const bool pin_verified = web_auth_verify_nvs_pin(s_unlock_pin);
#endif
    s_unlock_worker_result = storage_manager_nvs_unlock(pin_verified);
    memset(s_unlock_pin, 0, sizeof(s_unlock_pin));
    if (s_unlock_cancelled) {
        storage_manager_nvs_lock();
        s_unlock_worker_cancelled = true;
    }
    s_unlock_worker_done = true;

    /* Keep the task allocated but off-core until the LVGL timer reclaims it.
     * This lets vTaskDeleteWithCaps() free a PSRAM stack from another task. */
    for (;;) {
        vTaskSuspend(NULL);
    }
}

static void file_manager_unlock_release_worker_task(void)
{
    if (s_unlock_worker_task == NULL) {
        return;
    }

    if (s_unlock_worker_uses_psram_stack) {
#if FILE_MANAGER_UNLOCK_PSRAM_STACK_SUPPORTED
        vTaskDeleteWithCaps(s_unlock_worker_task);
#else
        /* Defensive fallback; this branch is unreachable without PSRAM support. */
        vTaskDelete(s_unlock_worker_task);
#endif
    } else {
        vTaskDelete(s_unlock_worker_task);
    }

    s_unlock_worker_task = NULL;
    s_unlock_worker_uses_psram_stack = false;
}

static void file_manager_unlock_submit_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED ||
        s_unlock_textarea == NULL || s_unlock_pending ||
        s_unlock_local_lockout) {
        return;
    }

    const char *pin = lv_textarea_get_text(s_unlock_textarea);
    if (pin == NULL ||
        strnlen(pin, WEB_AUTH_NVS_PIN_LENGTH + 1U) !=
            WEB_AUTH_NVS_PIN_LENGTH) {
        if (s_unlock_status_label != NULL) {
            lv_label_set_text(s_unlock_status_label, "Enter all six PIN digits.");
        }
        return;
    }

    (void)strlcpy(s_unlock_pin, pin, sizeof(s_unlock_pin));
    lv_textarea_set_text(s_unlock_textarea, "");
    lv_textarea_set_password_mode(s_unlock_textarea, true);
    s_unlock_pin_visible = false;
    if (s_unlock_eye_button != NULL) {
        lv_obj_t *eye_label = lv_obj_get_child(s_unlock_eye_button, 0);
        if (eye_label != NULL) lv_label_set_text(eye_label, LV_SYMBOL_EYE_OPEN);
    }
    s_unlock_pending = true;
    s_unlock_worker_done = false;
    s_unlock_cancelled = false;
    s_unlock_worker_cancelled = false;
    if (s_unlock_button != NULL) {
        lv_obj_add_state(s_unlock_button, LV_STATE_DISABLED);
    }
    if (s_unlock_status_label != NULL) {
        lv_label_set_text(s_unlock_status_label, "VERIFYING NVS PIN...");
    }
    file_manager_unlock_set_verifying(true);

    BaseType_t created = pdFAIL;
    s_unlock_worker_task = NULL;
    s_unlock_worker_uses_psram_stack = false;
#if FILE_MANAGER_UNLOCK_PSRAM_STACK_SUPPORTED
    s_unlock_worker_uses_psram_stack = true;
    created = xTaskCreateWithCaps(
        file_manager_unlock_worker, "nvs_unlock",
        FILE_MANAGER_UNLOCK_TASK_STACK_SIZE, NULL, 3U,
        &s_unlock_worker_task, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (created != pdPASS) {
        s_unlock_worker_task = NULL;
        s_unlock_worker_uses_psram_stack = false;
    }
#endif
    /* Keep PIN verification usable on builds/targets without available PSRAM. */
    if (created != pdPASS) {
        created = xTaskCreate(file_manager_unlock_worker, "nvs_unlock",
                              FILE_MANAGER_UNLOCK_TASK_STACK_SIZE, NULL, 3U,
                              &s_unlock_worker_task);
    }
    if (created != pdPASS) {
        memset(s_unlock_pin, 0, sizeof(s_unlock_pin));
        s_unlock_pending = false;
        s_unlock_worker_task = NULL;
        s_unlock_worker_uses_psram_stack = false;
        if (s_unlock_button != NULL) {
            lv_obj_remove_state(s_unlock_button, LV_STATE_DISABLED);
        }
        if (s_unlock_status_label != NULL) {
            lv_label_set_text(s_unlock_status_label, "Could not start verification task.");
        }
        file_manager_unlock_set_verifying(false);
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
        file_manager_load_directory();
    }
}

static void file_manager_open_unlock_popup(void)
{
    if (s_unlock_pending) {
        return;
    }
    file_manager_close_unlock_popup();

#if !FILE_MANAGER_QEMU_NVS_TEST_MODE
    if (!web_auth_is_configured()) {
        file_manager_set_status("OWNER ACCOUNT NOT SET UP", UI_COLOR_ORANGE);
        file_manager_show_preview(
            "Owner required",
            "Set up the Owner account through the device web dashboard before configuring the NVS PIN.");
        s_source = FILE_MANAGER_SOURCE_SD;
        file_manager_update_tabs();
        return;
    }
    if (!web_auth_nvs_pin_is_configured()) {
        file_manager_set_status("NVS PIN NOT SET", UI_COLOR_ORANGE);
        file_manager_show_preview(
            "NVS PIN required",
            "An Owner or Co-owner must set a six-digit NVS PIN from the web dashboard before local NVS Flash inspection can be unlocked. Admin accounts can still inspect NVS through the web dashboard.");
        s_source = FILE_MANAGER_SOURCE_SD;
        file_manager_update_tabs();
        return;
    }
#endif
    if (s_unlock_local_lockout &&
        lv_tick_elaps(s_unlock_lockout_started) < FILE_MANAGER_LOCKOUT_MS) {
        file_manager_set_status("NVS LOCKED - WAIT 30S", UI_COLOR_ORANGE);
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

    /* Keep the numeric PIN pad inside this modal. Its fixed-size button
     * matrix avoids invoking a text keyboard or opening the system IME. */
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

    s_unlock_pin_visible = false;

    /* Full-width PIN field. The prefix is a visual overlay, not textarea
     * content, so verification receives exactly the six entered digits. */
    s_unlock_textarea = lv_textarea_create(dialog);
    lv_obj_set_size(s_unlock_textarea, 280, 32);
    lv_obj_set_pos(s_unlock_textarea, 2, 4);
    lv_obj_set_style_bg_color(s_unlock_textarea,
                                ui_theme_get_color(UI_THEME_COLOR_CARD),
                                LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_unlock_textarea, LV_OPA_COVER,
                            LV_PART_MAIN);
    lv_obj_set_style_border_color(s_unlock_textarea,
                                    ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                    LV_PART_MAIN);
    lv_obj_set_style_border_color(s_unlock_textarea,
                                    ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                    LV_PART_MAIN | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(s_unlock_textarea, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(s_unlock_textarea, 6, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(s_unlock_textarea, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_left(s_unlock_textarea, 3, LV_PART_MAIN);
    lv_obj_set_style_pad_right(s_unlock_textarea, 3, LV_PART_MAIN);
    lv_obj_set_style_text_align(s_unlock_textarea, LV_TEXT_ALIGN_CENTER,
                                LV_PART_MAIN);
    lv_obj_set_style_text_align(s_unlock_textarea, LV_TEXT_ALIGN_CENTER,
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_text_color(s_unlock_textarea,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_set_style_text_color(s_unlock_textarea,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_textarea_set_one_line(s_unlock_textarea, true);
    lv_textarea_set_password_mode(s_unlock_textarea, true);
    lv_textarea_set_max_length(s_unlock_textarea, WEB_AUTH_NVS_PIN_LENGTH);
    lv_textarea_set_accepted_chars(s_unlock_textarea, "0123456789");
    lv_textarea_set_placeholder_text(s_unlock_textarea, "6-digit");
    lv_obj_add_state(s_unlock_textarea, LV_STATE_FOCUSED);

    lv_obj_t *prefix_label = lv_label_create(dialog);
    lv_label_set_text(prefix_label, "NVS PIN:");
    lv_obj_set_style_text_font(prefix_label, UI_FONT_REGULAR(10),
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(prefix_label,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_align_to(prefix_label, s_unlock_textarea,
                    LV_ALIGN_LEFT_MID, 9, 0);
    lv_obj_set_clickable(prefix_label, false);

    s_unlock_eye_button = ui_button_create_cancelable(dialog);
    lv_obj_set_size(s_unlock_eye_button, 26, 26);
    lv_obj_set_style_pad_all(s_unlock_eye_button, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_unlock_eye_button, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(s_unlock_eye_button, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_unlock_eye_button, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_align_to(s_unlock_eye_button, s_unlock_textarea,
                    FILE_MANAGER_UNLOCK_EYE_ALIGN,
                    FILE_MANAGER_UNLOCK_EYE_OFFSET_X,
                    FILE_MANAGER_UNLOCK_EYE_OFFSET_Y);
    lv_obj_add_event_cb(s_unlock_eye_button, file_manager_unlock_eye_event_cb,
                        LV_EVENT_CLICKED, NULL);
    lv_obj_t *eye_label = lv_label_create(s_unlock_eye_button);
    lv_label_set_text(eye_label, LV_SYMBOL_EYE_OPEN);
    lv_obj_set_style_text_font(eye_label, UI_FONT_REGULAR(16), LV_PART_MAIN);
    lv_obj_set_style_text_color(eye_label, ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_center(eye_label);

    s_unlock_status_label = lv_label_create(dialog);
    lv_label_set_text(s_unlock_status_label, "Enter the six-digit NVS PIN.");
    lv_obj_set_width(s_unlock_status_label, 280);
    lv_label_set_long_mode(s_unlock_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_unlock_status_label, UI_FONT_SEMIBOLD(8),
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_unlock_status_label,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_align(s_unlock_status_label, LV_ALIGN_BOTTOM_LEFT, 0, -27);

    s_unlock_spinner = lv_spinner_create(dialog);
    lv_obj_set_size(s_unlock_spinner, 18, 18);
    lv_spinner_set_anim_duration(s_unlock_spinner, 1000);
    lv_spinner_set_arc_sweep(s_unlock_spinner, 180);
    lv_obj_set_style_arc_width(s_unlock_spinner, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_unlock_spinner,
                               ui_theme_get_color(UI_THEME_COLOR_BORDER),
                               LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_unlock_spinner, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_unlock_spinner,
                               ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                               LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_unlock_spinner, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_unlock_spinner, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_border_opa(s_unlock_spinner, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_clickable(s_unlock_spinner, false);
    lv_obj_align_to(s_unlock_spinner, s_unlock_eye_button,
                    LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_hidden(s_unlock_spinner, true);

    s_unlock_cancel_button = file_manager_create_button(
        dialog, LV_SYMBOL_CLOSE " CANCEL",
        file_manager_unlock_cancel_event_cb, NULL, UI_COLOR_RED);
    lv_obj_set_size(s_unlock_cancel_button, 88, 22);
    lv_obj_align(s_unlock_cancel_button, LV_ALIGN_BOTTOM_LEFT, 24, 0);

    s_unlock_button = file_manager_create_button(
        dialog, LV_SYMBOL_OK " UNLOCK",
        file_manager_unlock_submit_event_cb, NULL, UI_COLOR_GREEN);
    lv_obj_set_size(s_unlock_button, 88, 22);
    lv_obj_align(s_unlock_button, LV_ALIGN_BOTTOM_RIGHT, -24, 0);

    if (s_unlock_local_lockout) {
        lv_obj_add_state(s_unlock_button, LV_STATE_DISABLED);
        lv_label_set_text(s_unlock_status_label,
                          "Too many attempts. Wait 30 seconds.");
    }

    static const char *pin_keypad_map[] = {
        "1", "2", "3", "\n",
        "4", "5", "6", "\n",
        "7", "8", "9", "\n",
        "DEL", "0", "CLR", NULL
    };
    s_unlock_keypad = lv_buttonmatrix_create(dialog);
    lv_obj_set_size(s_unlock_keypad, 275, 124);
    lv_obj_set_pos(s_unlock_keypad, 4, 45);
    lv_buttonmatrix_set_map(s_unlock_keypad, pin_keypad_map);
    lv_obj_set_click_focusable(s_unlock_keypad, false);
    lv_obj_add_event_cb(s_unlock_keypad, file_manager_keypad_event_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_set_style_bg_color(s_unlock_keypad,
                              ui_theme_get_color(UI_THEME_COLOR_PANEL),
                              LV_PART_MAIN);
    lv_obj_set_style_border_width(s_unlock_keypad, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_unlock_keypad, 1, LV_PART_MAIN);
    /* Keep the last row shadows inside the button-matrix clip area. */
    lv_obj_set_style_pad_bottom(s_unlock_keypad, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_unlock_keypad,
                              ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_ITEMS);
    lv_obj_set_style_text_color(s_unlock_keypad,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_ITEMS);
    lv_obj_set_style_border_color(s_unlock_keypad,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_ITEMS);
    lv_obj_set_style_bg_color(s_unlock_keypad,
                              ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                              LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_font(s_unlock_keypad,
                               UI_FONT_REGULAR(10), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(s_unlock_keypad,
                              ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_ITEMS | LV_STATE_DISABLED);
    lv_obj_set_style_text_color(s_unlock_keypad,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_ITEMS | LV_STATE_DISABLED);
    if (s_unlock_local_lockout) {
        lv_obj_add_state(s_unlock_keypad, LV_STATE_DISABLED);
    }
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

    /* The page has two vertical snap positions: the title header, and the
     * storage browser. The second position keeps the source selector visible
     * while the larger entries viewport scrolls independently. */
    lv_obj_set_scrollable(s_page, true);
    lv_obj_set_scroll_dir(s_page, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_page, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_snap_y(s_page, LV_SCROLL_SNAP_START);
    lv_obj_set_scroll_one(s_page, true);
    lv_obj_set_style_pad_top(s_page, 7, LV_PART_MAIN); /* Preserve current snap spacing. */
    lv_obj_add_event_cb(s_page, file_manager_page_scroll_end_event_cb,
                        LV_EVENT_SCROLL_END, NULL);

    lv_obj_t *header = ui_page_add_header(
        s_page, "File Manager",
        "Browse available External SD Card, Internal Flash Drive, and NVS Flash storages",
        UI_DEVICE_SOURCE_SD_CARD);
    lv_obj_set_snappable(header, true);

    s_browser_area = lv_obj_create(s_page);
    lv_obj_set_size(s_browser_area, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(s_browser_area, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_browser_area, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_browser_area, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_browser_area, 7, LV_PART_MAIN);
    lv_obj_set_flex_flow(s_browser_area, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_browser_area, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(s_browser_area, false);
    lv_obj_set_snappable(s_browser_area, true);
    /* NVS is always available; the Owner lock protects its contents. */
    ui_page_set_device_status(UI_DEVICE_SOURCE_NVS_FLASH,
                              UI_DEVICE_STATUS_GREEN);
    ui_page_set_device_status(UI_DEVICE_SOURCE_LITTLEFS,
        storage_manager_flash_is_mounted() ? UI_DEVICE_STATUS_GREEN : UI_DEVICE_STATUS_RED);
    ui_page_set_device_status(
        UI_DEVICE_SOURCE_SD_CARD,
        storage_manager_sd_is_mounted()
            ? UI_DEVICE_STATUS_GREEN : UI_DEVICE_STATUS_RED);

    lv_obj_t *source_bar = lv_obj_create(s_browser_area);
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
        source_bar, LV_SYMBOL_SD_CARD " SD",
        file_manager_sd_tab_event_cb, NULL, false);
    lv_obj_set_size(s_sd_tab, lv_pct(31), 25);

    s_flash_tab = file_manager_create_button(
        source_bar, LV_SYMBOL_DRIVE " FLASH",
        file_manager_flash_tab_event_cb, NULL, false);
    lv_obj_set_size(s_flash_tab, lv_pct(31), 25);

    s_nvs_tab = file_manager_create_button(
        source_bar, LV_SYMBOL_FLASH " NVS",
        file_manager_nvs_tab_event_cb, NULL, false);
    lv_obj_set_size(s_nvs_tab, lv_pct(31), 25);

    lv_obj_t *location_bar = lv_obj_create(s_browser_area);
    lv_obj_set_size(location_bar, lv_pct(100), 22);
    lv_obj_set_style_bg_opa(location_bar, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(location_bar, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(location_bar, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(location_bar, false);

    s_breadcrumb_label = lv_label_create(location_bar);
    ui_language_mark_dynamic_label(s_breadcrumb_label);
    lv_obj_set_width(s_breadcrumb_label, 176);
    lv_label_set_long_mode(s_breadcrumb_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_breadcrumb_label, UI_FONT_REGULAR(10),
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_breadcrumb_label,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_align(s_breadcrumb_label, LV_ALIGN_LEFT_MID, 0, 0);

    s_status_label = lv_label_create(location_bar);
    ui_language_mark_dynamic_label(s_status_label);
    lv_obj_set_width(s_status_label, 60);
    lv_label_set_long_mode(s_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(s_status_label, UI_FONT_SEMIBOLD(8),
                               LV_PART_MAIN);
    lv_obj_set_style_text_color(s_status_label,
                                ui_theme_get_color(UI_THEME_COLOR_MUTED),
                                LV_PART_MAIN);
    lv_obj_set_style_text_align(s_status_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    /* Keep the item count at the far-right end of the location bar; parent
     * navigation remains available through the ".." entry in the file list. */
    lv_obj_align(s_status_label, LV_ALIGN_RIGHT_MID, 0, 0);

    s_entries_container = lv_obj_create(s_browser_area);
    lv_obj_set_size(s_entries_container, lv_pct(103), 0);
    lv_obj_set_flex_grow(s_entries_container, 1);
    lv_obj_set_style_bg_opa(s_entries_container, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_entries_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_entries_container, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_right(s_entries_container, 14, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_entries_container, 0, LV_PART_MAIN);
    lv_obj_set_flex_flow(s_entries_container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_entries_container, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_entries_container, LV_SCROLLBAR_MODE_ON);
    lv_obj_set_style_width(s_entries_container, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(s_entries_container, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(s_entries_container,
                              ui_theme_get_color(UI_THEME_COLOR_MUTED),
                              LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(s_entries_container, LV_OPA_60,
                            LV_PART_SCROLLBAR);
    lv_obj_set_style_border_width(s_entries_container, 0, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_top(s_entries_container, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_bottom(s_entries_container, 3, LV_PART_SCROLLBAR);
    lv_obj_set_scrollable(s_entries_container, true);
    lv_obj_set_scroll_momentum(s_entries_container, true);
    lv_obj_set_scroll_chain_ver(s_entries_container, true);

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

    /* This function is called when File Lists becomes the active screen.
     * Reset the temporary expanded-position lock for the new visit. */
    s_browser_scroll_locked = false;
    lv_obj_set_scroll_dir(s_page, LV_DIR_VER);
    lv_obj_scroll_to_y(s_page, 0, LV_ANIM_OFF);

    if (s_source == FILE_MANAGER_SOURCE_NVS &&
        s_nvs_access_unlocked && storage_manager_nvs_is_unlocked()) {
        if (s_nvs_namespace[0] == '\0') {
            file_manager_load_nvs_namespaces();
        } else {
            file_manager_load_nvs_keys();
        }
    } else if (s_source == FILE_MANAGER_SOURCE_FLASH) {
        file_manager_update_tabs();
        file_manager_load_directory();
    } else {
        s_source = FILE_MANAGER_SOURCE_SD;
        file_manager_update_tabs();
        file_manager_load_directory();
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
