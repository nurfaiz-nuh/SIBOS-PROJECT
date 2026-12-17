#include "screens/terminal_screen.h"

#include "widgets/ui_components.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_language.h"
#include "custom_fonts.h"
#include "terminal_log.h"

#include "esp_attr.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TERMINAL_SCREEN_POLL_MS           250U
#define TERMINAL_SCREEN_BATCH_SIZE        16U
#define TERMINAL_SCREEN_FILTER_WIDTH      35
#define TERMINAL_SCREEN_ROW_POOL_SIZE     16U
#define TERMINAL_SCREEN_LINE_SPACE        1
#define TERMINAL_SCREEN_TEXT_RIGHT_INSET  2
#define TERMINAL_SCREEN_TEXT_TOP_INSET    4
#define TERMINAL_SCREEN_TEXT_BOTTOM_INSET 4
#define TERMINAL_SCREEN_ROW_TEXT_SIZE    (TERMINAL_LOG_ENTRY_TEXT_MAX + 48U)

typedef enum {
    TERMINAL_FILTER_ALL = 0,
    TERMINAL_FILTER_INFO,
    TERMINAL_FILTER_WARNING,
    TERMINAL_FILTER_ERROR,
    TERMINAL_FILTER_COUNT
} terminal_filter_t;

typedef struct {
    lv_coord_t height;
    lv_coord_t separator_y;
} terminal_screen_render_entry_t;

typedef struct {
    size_t history_index;
    lv_coord_t y;
} terminal_screen_visible_row_t;

typedef struct {
    lv_obj_t *label;
    char text[TERMINAL_SCREEN_ROW_TEXT_SIZE];
    size_t history_index;
    uint32_t sequence;
    lv_coord_t y;
    lv_coord_t height;
    lv_coord_t separator_y;
    bool assigned;
} terminal_screen_row_slot_t;

static lv_obj_t *s_page;
static lv_obj_t *s_content;
static lv_obj_t *s_toolbar;
static lv_obj_t *s_log_panel;
static lv_obj_t *s_log_view;
static lv_obj_t *s_log_canvas;
static lv_obj_t *s_filter_buttons[TERMINAL_FILTER_COUNT];
static lv_obj_t *s_filter_labels[TERMINAL_FILTER_COUNT];
static lv_obj_t *s_status_label;
static lv_obj_t *s_pause_button_label;
static lv_timer_t *s_poll_timer;

static EXT_RAM_BSS_ATTR terminal_log_entry_t
    s_log_batch[TERMINAL_LOG_ENTRY_CAPACITY];
static EXT_RAM_BSS_ATTR terminal_log_entry_t
    s_log_history[TERMINAL_LOG_ENTRY_CAPACITY];
static EXT_RAM_BSS_ATTR terminal_screen_render_entry_t
    s_log_render_entries[TERMINAL_LOG_ENTRY_CAPACITY];
static EXT_RAM_BSS_ATTR terminal_screen_visible_row_t
    s_visible_rows[TERMINAL_LOG_ENTRY_CAPACITY];
static EXT_RAM_BSS_ATTR terminal_screen_row_slot_t
    s_row_slots[TERMINAL_SCREEN_ROW_POOL_SIZE];
static size_t s_visible_row_count;
static size_t s_log_history_count;
static size_t s_visible_line_count;
static lv_coord_t s_log_total_height;
static char s_status_text[40];
static uint32_t s_last_sequence;
static terminal_filter_t s_filter = TERMINAL_FILTER_ALL;
static bool s_created;
static bool s_active;
static bool s_paused;
static bool s_history_loaded;
static bool s_expand_pending;
static bool s_expanded;

static void terminal_screen_expand_to_content(void);

static bool terminal_screen_entry_matches_filter(char level)
{
    switch (s_filter) {
    case TERMINAL_FILTER_INFO:
        return level == 'I';
    case TERMINAL_FILTER_WARNING:
        return level == 'W';
    case TERMINAL_FILTER_ERROR:
        return level == 'E';
    case TERMINAL_FILTER_ALL:
    default:
        return level == 'I' || level == 'W' || level == 'E';
    }
}

static lv_color_t terminal_screen_level_color(char level)
{
    switch (level) {
    case 'I':
        return ui_theme_get_color(UI_THEME_COLOR_GREEN);
    case 'W':
        return lv_color_hex(UI_COLOR_ORANGE);
    case 'E':
        return lv_color_hex(UI_COLOR_RED);
    case 'A':
    default:
        return ui_theme_get_color(UI_THEME_COLOR_ACCENT);
    }
}

static void terminal_screen_set_status_text(const char *text)
{
    if (s_status_label == NULL || text == NULL) return;
    const char *current = lv_label_get_text(s_status_label);
    if (current != NULL && strcmp(current, text) == 0) return;

    (void)strlcpy(s_status_text, text, sizeof(s_status_text));
    lv_label_set_text_static(s_status_label, s_status_text);
}

static void terminal_screen_update_status(void)
{
    char status[sizeof(s_status_text)];
    const char *state_text = ui_language_translate_text(
        s_paused ? "PAUSED" : "LIVE");
    const char *lines_text = ui_language_translate_text("LINES");
    (void)snprintf(status, sizeof(status), "%s | %u %s",
                   state_text != NULL ? state_text : (s_paused ? "PAUSED" : "LIVE"),
                   (unsigned)s_visible_line_count,
                   lines_text != NULL ? lines_text : "LINES");
    terminal_screen_set_status_text(status);

    if (s_pause_button_label != NULL) {
        const char *fallback = s_paused ? "RESUME" : "PAUSE";
        const char *text = ui_language_translate_text(fallback);
        if (text == NULL) text = fallback;
        const char *current = lv_label_get_text(s_pause_button_label);
        if (current == NULL || strcmp(current, text) != 0) {
            lv_label_set_text_static(s_pause_button_label, text);
        }
    }
}

static lv_coord_t terminal_screen_log_text_width(void)
{
    /* Prefer the actual laid-out viewport width. Keeping a small additional
     * inset on the right makes the end of wrapped lines visually unambiguous. */
    if (s_log_view != NULL) {
        lv_area_t view_content;
        lv_obj_get_content_coords(s_log_view, &view_content);
        const int32_t available_width = lv_area_get_width(&view_content);
        if (available_width > 80) {
            return (lv_coord_t)LV_MAX(
                80, available_width - TERMINAL_SCREEN_TEXT_RIGHT_INSET);
        }
    }

    /* Fallback for the brief interval before the scroll view has completed
     * its first layout. */
    const lv_display_t *display = s_page != NULL
        ? lv_obj_get_display(s_page) : lv_display_get_default();
    const int32_t display_width = display != NULL
        ? lv_display_get_horizontal_resolution(display) : 320;
    const int32_t reserved_width =
        (2 * 8) + 5 + TERMINAL_SCREEN_FILTER_WIDTH + (2 * 5) + (2 * 1) +
        TERMINAL_SCREEN_TEXT_RIGHT_INSET;
    return (lv_coord_t)LV_MAX(80, display_width - reserved_width);
}

static const char *terminal_screen_level_hex(char level)
{
    switch (level) {
    case 'I': return "34D399";
    case 'W': return "FBBF24";
    case 'E': return "FB7185";
    default:  return "38BDF8";
    }
}

static void terminal_screen_format_entry_text(
    const terminal_log_entry_t *entry, char *buffer, size_t buffer_size)
{
    if (entry == NULL || buffer == NULL || buffer_size == 0U) return;

    const char *message = entry->text;
    while (*message == ' ' || *message == '\t') ++message;
    if (*message == entry->level) {
        ++message;
        if (*message == ' ' || *message == '\t') ++message;
    }

    const int written = snprintf(
        buffer, buffer_size, "#%s %c# %s\n\n",
        terminal_screen_level_hex(entry->level), entry->level, message);
    if (written < 0 || (size_t)written >= buffer_size) {
        buffer[0] = '\0';
    }
}

static void terminal_screen_cache_entry(size_t index)
{
    if (index >= s_log_history_count) return;

    const terminal_log_entry_t *entry = &s_log_history[index];
    terminal_screen_render_entry_t *render = &s_log_render_entries[index];
    char segment[TERMINAL_SCREEN_ROW_TEXT_SIZE];
    terminal_screen_format_entry_text(entry, segment, sizeof(segment));

    const lv_font_t *font = custom_font_get_terminal_monospace();
    const int32_t line_height = lv_font_get_line_height(font);
    if (segment[0] == '\0') {
        render->height = (lv_coord_t)LV_MAX(1, line_height);
        render->separator_y = render->height / 2;
        return;
    }

    lv_point_t segment_size = {0};
    lv_text_get_size(&segment_size, segment, font, 0,
                     TERMINAL_SCREEN_LINE_SPACE,
                     terminal_screen_log_text_width(),
                     LV_TEXT_FLAG_RECOLOR);

    /* Keep the same two-newline spacing used by the previous single-label
     * renderer. The final empty line is clipped by the row's fixed height. */
    render->height = (lv_coord_t)LV_MAX(1, segment_size.y - line_height);
    render->separator_y = (lv_coord_t)LV_MAX(
        1, segment_size.y - (line_height + TERMINAL_SCREEN_LINE_SPACE) -
               (line_height / 2));
}

static void terminal_screen_draw_row_separator_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_DRAW_POST) return;

    terminal_screen_row_slot_t *slot = lv_event_get_user_data(event);
    if (slot == NULL || !slot->assigned) return;

    lv_layer_t *layer = lv_event_get_layer(event);
    if (layer == NULL) return;

    lv_obj_t *label = lv_event_get_current_target(event);
    lv_area_t label_area;
    lv_obj_get_content_coords(label, &label_area);

    const int32_t y = label_area.y1 + slot->separator_y;
    if (y < label_area.y1 || y > label_area.y2) return;

    lv_draw_line_dsc_t line_dsc;
    lv_draw_line_dsc_init(&line_dsc);
    line_dsc.base.layer = layer;
    line_dsc.color = ui_theme_get_color(UI_THEME_COLOR_BORDER);
    line_dsc.width = 1;
    line_dsc.opa = LV_OPA_COVER;
    line_dsc.p1.x = label_area.x1;
    line_dsc.p1.y = y;
    line_dsc.p2.x = label_area.x2;
    line_dsc.p2.y = y;
    lv_draw_line(layer, &line_dsc);
}

static void terminal_screen_refresh_visible_rows(void)
{
    if (s_log_view == NULL || s_log_canvas == NULL) return;

    lv_area_t view_area;
    lv_obj_get_content_coords(s_log_view, &view_area);
    const int32_t viewport_height = lv_area_get_height(&view_area);
    const int32_t scroll_y = lv_obj_get_scroll_y(s_log_view);
    const int32_t viewport_bottom = scroll_y + viewport_height;

    /* Find the first row intersecting the viewport. Keep one preceding row
     * assigned as a small overscan buffer for smooth scrolling. */
    size_t low = 0U;
    size_t high = s_visible_row_count;
    while (low < high) {
        const size_t middle = low + ((high - low) / 2U);
        const terminal_screen_visible_row_t *row = &s_visible_rows[middle];
        const terminal_screen_render_entry_t *render =
            &s_log_render_entries[row->history_index];
        if ((int32_t)row->y + render->height <= scroll_y) {
            low = middle + 1U;
        } else {
            high = middle;
        }
    }

    size_t first = low;
    if (first > 0U) --first;

    const lv_coord_t text_width =
        (lv_coord_t)terminal_screen_log_text_width();

    for (size_t slot_index = 0U;
         slot_index < TERMINAL_SCREEN_ROW_POOL_SIZE; ++slot_index) {
        terminal_screen_row_slot_t *slot = &s_row_slots[slot_index];
        if (slot->label == NULL) continue;

        const size_t visible_index = first + slot_index;
        if (visible_index >= s_visible_row_count ||
            (int32_t)s_visible_rows[visible_index].y > viewport_bottom) {
            if (slot->assigned) {
                lv_obj_set_hidden(slot->label, true);
                slot->assigned = false;
            }
            continue;
        }

        const terminal_screen_visible_row_t *row =
            &s_visible_rows[visible_index];
        const size_t history_index = row->history_index;
        const terminal_log_entry_t *entry = &s_log_history[history_index];
        const terminal_screen_render_entry_t *render =
            &s_log_render_entries[history_index];

        if (!slot->assigned || slot->history_index != history_index ||
            slot->sequence != entry->sequence || slot->y != row->y ||
            slot->height != render->height ||
            slot->separator_y != render->separator_y) {
            terminal_screen_format_entry_text(
                entry, slot->text, sizeof(slot->text));
            lv_label_set_text_static(slot->label, slot->text);
            lv_obj_set_size(slot->label, text_width, render->height);
            lv_obj_set_pos(slot->label, 0, row->y);
            slot->history_index = history_index;
            slot->sequence = entry->sequence;
            slot->y = row->y;
            slot->height = render->height;
            slot->separator_y = render->separator_y;
            slot->assigned = true;
            lv_obj_set_hidden(slot->label, false);
        }
    }
}

static void terminal_screen_render_history(bool follow_bottom)
{
    if (s_log_view == NULL || s_log_canvas == NULL) return;

    const int32_t previous_scroll = lv_obj_get_scroll_y(s_log_view);
    const bool was_at_bottom = lv_obj_get_scroll_bottom(s_log_view) <= 2;
    int32_t accumulated_height = TERMINAL_SCREEN_TEXT_TOP_INSET;

    s_visible_row_count = 0U;
    s_visible_line_count = 0U;

    for (size_t index = 0U; index < s_log_history_count; ++index) {
        const terminal_log_entry_t *entry = &s_log_history[index];
        if (!terminal_screen_entry_matches_filter(entry->level)) continue;

        if (s_visible_row_count >= TERMINAL_LOG_ENTRY_CAPACITY) break;
        s_visible_rows[s_visible_row_count].history_index = index;
        s_visible_rows[s_visible_row_count].y =
            (lv_coord_t)accumulated_height;
        accumulated_height += s_log_render_entries[index].height;
        ++s_visible_row_count;
        ++s_visible_line_count;
    }

    accumulated_height += TERMINAL_SCREEN_TEXT_BOTTOM_INSET;
    s_log_total_height = (lv_coord_t)LV_MAX(1, LV_MIN(
        accumulated_height, (int32_t)LV_COORD_MAX));
    lv_obj_set_size(s_log_canvas, terminal_screen_log_text_width(),
                    s_log_total_height);
    lv_obj_update_layout(s_log_view);
    lv_obj_scroll_to_y(s_log_view,
                       (follow_bottom || was_at_bottom)
                           ? LV_COORD_MAX : previous_scroll,
                       LV_ANIM_OFF);
    terminal_screen_refresh_visible_rows();
    terminal_screen_update_status();
}

static void terminal_screen_page_scroll_begin_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_SCROLL_BEGIN ||
        !s_active || s_expanded || s_expand_pending || s_page == NULL) {
        return;
    }

    /* SCROLL_BEGIN from the log view bubbles to this page. Its own scroll
     * should cue the fixed page animation; page scrolling itself uses the
     * native two-position snap just like File Manager. */
    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL || lv_indev_get_state(indev) != LV_INDEV_STATE_PRESSED ||
        lv_indev_get_scroll_obj(indev) != s_log_view) {
        return;
    }

    /* Negative Y means the finger is moving up: move toward the lower snap
     * position. A downward/backward drag must remain free to return to header. */
    lv_point_t movement = {0};
    lv_indev_get_vect(indev, &movement);
    if (movement.y < 0) {
        terminal_screen_expand_to_content();
    }
}

static void terminal_screen_log_scroll_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_SCROLL) {
        terminal_screen_refresh_visible_rows();
    }
}

static void terminal_screen_update_filter_buttons(void)
{
    static const char labels[TERMINAL_FILTER_COUNT] = {'A', 'I', 'W', 'E'};
    for (size_t index = 0U; index < TERMINAL_FILTER_COUNT; ++index) {
        lv_obj_t *button = s_filter_buttons[index];
        lv_obj_t *label = s_filter_labels[index];
        if (button == NULL || label == NULL) continue;

        const bool selected = ((terminal_filter_t)index == s_filter);
        const lv_color_t color = terminal_screen_level_color(labels[index]);
        lv_obj_set_style_bg_color(
            button, selected ? color : ui_theme_get_color(UI_THEME_COLOR_PANEL),
            LV_PART_MAIN);
        lv_obj_set_style_bg_opa(button, selected ? LV_OPA_30 : LV_OPA_COVER,
                                LV_PART_MAIN);
        lv_obj_set_style_border_color(
            button, selected ? color : ui_theme_get_color(UI_THEME_COLOR_BORDER),
            LV_PART_MAIN);
        lv_obj_set_style_border_width(button, selected ? 2 : 1, LV_PART_MAIN);
        lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
    }
}

static void terminal_screen_push_entry(const terminal_log_entry_t *entry)
{
    if (entry == NULL) return;

    if (s_log_history_count >= TERMINAL_LOG_ENTRY_CAPACITY) {
        memmove(s_log_history, s_log_history + 1U,
                (TERMINAL_LOG_ENTRY_CAPACITY - 1U) *
                    sizeof(s_log_history[0]));
        memmove(s_log_render_entries, s_log_render_entries + 1U,
                (TERMINAL_LOG_ENTRY_CAPACITY - 1U) *
                    sizeof(s_log_render_entries[0]));
        --s_log_history_count;
    }

    s_log_history[s_log_history_count++] = *entry;
    terminal_screen_cache_entry(s_log_history_count - 1U);
}

static void terminal_screen_poll(size_t batch_capacity)
{
    if (!s_created || !s_active || s_paused || s_log_view == NULL) return;
    if (batch_capacity == 0U || batch_capacity > TERMINAL_LOG_ENTRY_CAPACITY) {
        batch_capacity = TERMINAL_SCREEN_BATCH_SIZE;
    }

    size_t count = 0U;
    uint32_t latest_sequence = 0U;
    bool dropped = false;
    const esp_err_t error = terminal_log_read_since(
        s_last_sequence, s_log_batch, batch_capacity,
        &count, &latest_sequence, &dropped);

    if (error != ESP_OK) {
        terminal_screen_set_status_text(
            error == ESP_ERR_INVALID_STATE
                ? "LOG CAPTURE UNAVAILABLE" : "LOG READ ERROR");
        return;
    }

    bool changed = false;

    if (dropped) {
        terminal_log_entry_t warning = {0};
        warning.level = 'W';
        (void)strlcpy(warning.text,
                      "W [WARN] Older log entries were overwritten before display.",
                      sizeof(warning.text));
        terminal_screen_push_entry(&warning);
        changed = true;
    }

    /* When the entire 80-entry source ring was lost behind the cursor, keep
     * the warning visible by reserving one history slot for it. */
    const size_t first_entry = dropped && count == TERMINAL_LOG_ENTRY_CAPACITY
        ? 1U : 0U;
    for (size_t index = first_entry; index < count; ++index) {
        terminal_screen_push_entry(&s_log_batch[index]);
        s_last_sequence = s_log_batch[index].sequence;
        changed = true;
    }

    (void)latest_sequence;
    s_history_loaded = true;
    if (changed) terminal_screen_render_history(false);
    else terminal_screen_update_status();
}

static void terminal_screen_poll_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    if (s_paused) {
        /* Keep generated status text synchronized with language changes
         * even though log polling itself is paused. */
        terminal_screen_update_status();
        return;
    }
    terminal_screen_poll(TERMINAL_SCREEN_BATCH_SIZE);
}

static void terminal_screen_expand_to_content(void)
{
    if (!s_active || s_expanded || s_expand_pending ||
        s_page == NULL || s_content == NULL) {
        return;
    }

    s_expand_pending = true;
    lv_obj_update_layout(s_page);
    lv_obj_scroll_to_view(s_content, LV_ANIM_ON);
}

static void terminal_screen_expand_after_button_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        terminal_screen_expand_to_content();
    }
}

static void terminal_screen_page_click_event_cb(lv_event_t *event)
{
    /* Preserve tap-to-expand, but do not react to touch-down: LVGL has not
     * identified the user's scroll direction at that point. */
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) {
        terminal_screen_expand_to_content();
    }
}

static void terminal_screen_page_scroll_end_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_SCROLL_END || s_page == NULL ||
        lv_event_get_target_obj(event) != s_page || s_expanded) {
        return;
    }

    /* Match File Manager: lock only after the page has actually snapped down
     * past the header. An upward/backward scroll that returns to the top
     * remains unlocked and can be attempted again. */
    if (lv_obj_get_scroll_y(s_page) > 10) {
        s_expand_pending = false;
        s_expanded = true;
        lv_obj_set_scroll_dir(s_page, LV_DIR_NONE);
    } else {
        s_expand_pending = false;
    }
}

static void terminal_screen_clear_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;

    size_t count = 0U;
    uint32_t latest_sequence = s_last_sequence;
    bool dropped = false;
    if (terminal_log_read_since(0U, s_log_batch, 1U,
                                &count, &latest_sequence, &dropped) == ESP_OK) {
        s_last_sequence = latest_sequence;
    }

    s_log_history_count = 0U;
    terminal_screen_render_history(true);
}

static void terminal_screen_pause_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    s_paused = !s_paused;
    if (!s_paused) terminal_screen_poll(TERMINAL_LOG_ENTRY_CAPACITY);
    terminal_screen_update_status();
}

static void terminal_screen_filter_event_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;

    const intptr_t selected = (intptr_t)lv_event_get_user_data(event);
    if (selected < TERMINAL_FILTER_ALL || selected >= TERMINAL_FILTER_COUNT) {
        return;
    }

    s_filter = (terminal_filter_t)selected;
    terminal_screen_update_filter_buttons();
    terminal_screen_render_history(true);
}

static void terminal_screen_create_row_pool(void)
{
    if (s_log_canvas == NULL) return;

    const lv_coord_t text_width =
        (lv_coord_t)terminal_screen_log_text_width();
    for (size_t index = 0U;
         index < TERMINAL_SCREEN_ROW_POOL_SIZE; ++index) {
        terminal_screen_row_slot_t *slot = &s_row_slots[index];
        slot->history_index = SIZE_MAX;
        slot->assigned = false;

        lv_obj_t *label = lv_label_create(s_log_canvas);
        slot->label = label;
        if (label == NULL) continue;

        lv_label_set_recolor(label, true);
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_obj_set_size(label, text_width, 1);
        lv_obj_set_style_text_font(
            label, custom_font_get_terminal_monospace(), LV_PART_MAIN);
        lv_obj_set_style_text_color(
            label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
        lv_obj_set_style_text_line_space(
            label, TERMINAL_SCREEN_LINE_SPACE, LV_PART_MAIN);
        lv_obj_add_event_cb(label, terminal_screen_draw_row_separator_cb,
                            LV_EVENT_DRAW_POST, slot);
        lv_obj_set_event_bubble(label, true);
        lv_obj_set_hidden(label, true);
    }
}

static lv_obj_t *terminal_screen_create_button(lv_obj_t *parent,
                                               const char *text,
                                               int32_t width,
                                               lv_event_cb_t callback,
                                               lv_obj_t **label_out)
{
    lv_obj_t *button = ui_button_create_cancelable(parent);
    if (button == NULL) return NULL;

    lv_obj_set_size(button, width, 23);
    lv_obj_set_style_bg_color(button, ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(button, ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(button, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_all(button, 2, LV_PART_MAIN);
    lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(button, terminal_screen_expand_after_button_cb,
                        LV_EVENT_CLICKED, NULL);
    lv_obj_set_event_bubble(button, true);

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text_static(label, ui_language_translate_text(text));
    lv_obj_set_style_text_font(label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(label, ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_center(label);
    lv_obj_set_event_bubble(label, true);
    if (label_out != NULL) *label_out = label;
    return button;
}

static lv_obj_t *terminal_screen_create_filter_button(lv_obj_t *parent,
                                                      terminal_filter_t filter,
                                                      char letter)
{
    lv_obj_t *button = ui_button_create_cancelable(parent);
    if (button == NULL) return NULL;

    /* Flex-grow each filter control equally so the four buttons fill the
     * complete rail height from its top edge to its bottom edge. */
    lv_obj_set_size(button, lv_pct(100), 0);
    lv_obj_set_flex_grow(button, 1);
    lv_obj_set_style_bg_color(button, ui_theme_get_color(UI_THEME_COLOR_PANEL),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(button, ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(button, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_all(button, 1, LV_PART_MAIN);
    lv_obj_add_event_cb(button, terminal_screen_filter_event_cb,
                        LV_EVENT_CLICKED, (void *)(intptr_t)filter);
    lv_obj_add_event_cb(button, terminal_screen_expand_after_button_cb,
                        LV_EVENT_CLICKED, NULL);
    lv_obj_set_event_bubble(button, true);

    lv_obj_t *label = lv_label_create(button);
    char text[2] = {letter, '\0'};
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, UI_FONT_BOLD(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(label, terminal_screen_level_color(letter),
                                LV_PART_MAIN);
    lv_obj_center(label);
    lv_obj_set_event_bubble(label, true);

    s_filter_buttons[filter] = button;
    s_filter_labels[filter] = label;
    return button;
}

lv_obj_t *terminal_screen_create(lv_obj_t *parent)
{
    if (parent == NULL) return NULL;

    s_page = ui_page_create(parent);
    if (s_page == NULL) return NULL;

    /* Match File Manager's two-position page: taps and downward page
     * scrolling animate the title header out of view and reveal the log area. */
    lv_obj_set_scrollable(s_page, true);
    lv_obj_set_scroll_dir(s_page, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_page, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_snap_y(s_page, LV_SCROLL_SNAP_START);
    lv_obj_set_scroll_one(s_page, true);
    lv_obj_set_style_pad_top(s_page, 7, LV_PART_MAIN);
    lv_obj_add_event_cb(s_page, terminal_screen_page_click_event_cb,
                        LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s_page, terminal_screen_page_scroll_begin_event_cb,
                        LV_EVENT_SCROLL_BEGIN, NULL);
    lv_obj_add_event_cb(s_page, terminal_screen_page_scroll_end_event_cb,
                        LV_EVENT_SCROLL_END, NULL);

    lv_obj_t *header = ui_page_add_header(
        s_page, "Terminal", "Live ESP-IDF application log",
        UI_DEVICE_SOURCE_NONE);
    lv_obj_set_snappable(header, true);
    lv_obj_set_event_bubble(header, true);

    /* ui_page_add_header() returns its status dot. Enable press bubbling on
     * the header container and its title/subtitle labels as well, so taps
     * anywhere in the title area reach the page snap handler. */
    lv_obj_t *header_container = lv_obj_get_child(s_page, 0);
    if (header_container != NULL) {
        lv_obj_set_snappable(header_container, true);
        lv_obj_set_event_bubble(header_container, true);
        const uint32_t header_child_count =
            lv_obj_get_child_count(header_container);
        for (uint32_t index = 0U; index < header_child_count; ++index) {
            lv_obj_set_event_bubble(
                lv_obj_get_child(header_container, index), true);
        }
    }

    s_content = lv_obj_create(s_page);
    lv_obj_set_size(s_content, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(s_content, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_content, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_content, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_content, 7, LV_PART_MAIN);
    lv_obj_set_flex_flow(s_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_content, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(s_content, false);
    lv_obj_set_snappable(s_content, true);
    lv_obj_set_event_bubble(s_content, true);

    s_toolbar = lv_obj_create(s_content);
    /* Leave enough vertical room for the default button shadows. The previous
     * 25 px rail matched the 23 px button bodies but clipped their shadows. */
    lv_obj_set_size(s_toolbar, lv_pct(100), 33);
    lv_obj_set_style_bg_opa(s_toolbar, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_toolbar, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_toolbar, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_top(s_toolbar, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(s_toolbar, 5, LV_PART_MAIN);
    lv_obj_set_overflow_visible(s_toolbar, true);
    lv_obj_set_style_pad_column(s_toolbar, 5, LV_PART_MAIN);
    lv_obj_set_flex_flow(s_toolbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_toolbar, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(s_toolbar, false);
    lv_obj_set_event_bubble(s_toolbar, true);

    s_status_label = lv_label_create(s_toolbar);
    lv_label_set_text_static(s_status_label, "LIVE | 0 LINES");
    lv_obj_set_style_text_font(s_status_label, UI_FONT_SEMIBOLD(8), LV_PART_MAIN);
    lv_obj_set_style_text_color(s_status_label,
                                ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                LV_PART_MAIN);
    lv_obj_set_flex_grow(s_status_label, 1);
    lv_obj_set_event_bubble(s_status_label, true);

    (void)terminal_screen_create_button(s_toolbar, "CLEAR", 46,
                                        terminal_screen_clear_event_cb, NULL);
    (void)terminal_screen_create_button(s_toolbar, "PAUSE", 48,
                                        terminal_screen_pause_event_cb,
                                        &s_pause_button_label);

    s_log_panel = lv_obj_create(s_content);
    lv_obj_set_size(s_log_panel, lv_pct(100), 0);
    lv_obj_set_flex_grow(s_log_panel, 1);
    lv_obj_set_style_bg_opa(s_log_panel, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_log_panel, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_log_panel, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_column(s_log_panel, 5, LV_PART_MAIN);
    lv_obj_set_flex_flow(s_log_panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_log_panel, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_scrollable(s_log_panel, false);
    lv_obj_set_event_bubble(s_log_panel, true);

    s_log_view = lv_obj_create(s_log_panel);
    lv_obj_set_size(s_log_view, 0, lv_pct(100));
    lv_obj_set_flex_grow(s_log_view, 1);
    lv_obj_set_style_bg_color(s_log_view,
                              ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_log_view, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_log_view,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_width(s_log_view, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(s_log_view, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_log_view, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_log_view, 10, LV_PART_MAIN);
    /* The scroll view contains one virtual canvas. Only a fixed pool of row
     * labels is attached to it; those labels are rebound as the viewport moves. */
    lv_obj_set_style_width(s_log_view, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(s_log_view, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(s_log_view, 2, LV_PART_SCROLLBAR);
    lv_obj_set_scrollable(s_log_view, true);
    lv_obj_set_scroll_dir(s_log_view, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_log_view, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_scroll_chain_ver(s_log_view, true);
    lv_obj_set_event_bubble(s_log_view, true);
    lv_obj_add_event_cb(s_log_view, terminal_screen_log_scroll_event_cb,
                        LV_EVENT_SCROLL, NULL);

    s_log_canvas = lv_obj_create(s_log_view);
    lv_obj_set_pos(s_log_canvas, 0, 0);
    lv_obj_set_size(s_log_canvas, terminal_screen_log_text_width(), 1);
    lv_obj_set_style_bg_opa(s_log_canvas, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_log_canvas, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_log_canvas, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(s_log_canvas, false);
    /* Let taps inside virtualized log rows bubble to the page-level
     * CLICKED handler, while scroll gestures remain owned by s_log_view. */
    lv_obj_set_event_bubble(s_log_canvas, true);
    terminal_screen_create_row_pool();

    lv_obj_t *filter_bar = lv_obj_create(s_log_panel);
    lv_obj_set_size(filter_bar, TERMINAL_SCREEN_FILTER_WIDTH, lv_pct(100));
    lv_obj_set_style_bg_opa(filter_bar, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(filter_bar, 0, LV_PART_MAIN);
    /* Reserve room around every flex-grown button for its drop shadow. The
     * wider rail keeps the visible button width unchanged after padding. */
    lv_obj_set_style_pad_all(filter_bar, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_row(filter_bar, 4, LV_PART_MAIN);
    lv_obj_set_overflow_visible(filter_bar, true);
    lv_obj_set_flex_flow(filter_bar, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(filter_bar, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollable(filter_bar, false);
    lv_obj_set_event_bubble(filter_bar, true);

    (void)terminal_screen_create_filter_button(filter_bar,
        TERMINAL_FILTER_ALL, 'A');
    (void)terminal_screen_create_filter_button(filter_bar,
        TERMINAL_FILTER_INFO, 'I');
    (void)terminal_screen_create_filter_button(filter_bar,
        TERMINAL_FILTER_WARNING, 'W');
    (void)terminal_screen_create_filter_button(filter_bar,
        TERMINAL_FILTER_ERROR, 'E');

    /* Finalize the row layout only after the filter rail exists. Otherwise
     * the flex-grown log view initially measures at the full panel width,
     * and cached text lines extend beneath the filter rail. */
    lv_obj_update_layout(s_page);
    lv_obj_set_width(s_log_canvas, terminal_screen_log_text_width());

    s_created = true;
    s_active = false;
    s_paused = false;
    s_history_loaded = false;
    s_expand_pending = false;
    s_expanded = false;
    s_filter = TERMINAL_FILTER_ALL;
    terminal_screen_update_filter_buttons();

    s_poll_timer = lv_timer_create(terminal_screen_poll_timer_cb,
                                   TERMINAL_SCREEN_POLL_MS, NULL);
    if (s_poll_timer != NULL) lv_timer_pause(s_poll_timer);
    terminal_screen_update_status();
    return s_page;
}

void terminal_screen_set_active(bool active)
{
    if (!s_created || s_active == active) return;
    s_active = active;

    if (active) {
        /* Every visit starts in the compact title position. A touch expands
         * the content once; the page stays locked there until it is left. */
        s_expand_pending = false;
        s_expanded = false;
        lv_obj_set_scroll_dir(s_page, LV_DIR_VER);
        lv_obj_scroll_to_y(s_page, 0, LV_ANIM_OFF);

        if (!s_history_loaded) {
            terminal_screen_poll(TERMINAL_LOG_ENTRY_CAPACITY);
        } else {
            terminal_screen_poll(TERMINAL_SCREEN_BATCH_SIZE);
        }
        if (s_poll_timer != NULL) lv_timer_resume(s_poll_timer);
    } else {
        if (s_poll_timer != NULL) lv_timer_pause(s_poll_timer);
    }
}
