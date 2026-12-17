#include "widgets/ui_theme.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_theme_config.h"

#include "widgets/ui_components.h"
#include "widgets/insert_wifi.h"
#include "include/lvgl/themes/lv_theme_default.h"

#include "esp_log.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TAG "ui_theme"
#define UI_THEME_PAGE_ROOT_LIMIT 12U
#define UI_THEME_WALK_STACK_DEPTH 64U
#define UI_THEME_REFRESH_BATCH_OBJECTS 8U
#define UI_THEME_REFRESH_BATCH_MS 2U
#define UI_THEME_REFRESH_TIMER_MS 10U

typedef struct {
    lv_obj_t *object;
    uint32_t next_child;
    bool self_processed;
    int16_t page_root_index;
} ui_theme_walk_frame_t;

typedef struct {
    lv_obj_t *root;
    uint32_t generation;
} ui_theme_page_root_t;

static lv_display_t *s_display;
static lv_timer_t *s_refresh_timer;
static ui_theme_walk_frame_t s_refresh_stack[UI_THEME_WALK_STACK_DEPTH];
static uint32_t s_refresh_stack_depth;
static ui_theme_page_root_t s_page_roots[UI_THEME_PAGE_ROOT_LIMIT];
static uint32_t s_theme_generation = 1U;
static uint32_t s_walk_generation;
static uint32_t s_walk_started_tick;
static uint32_t s_walk_processed_objects;

#if SIBOS_CFG_UI_THEME_BOOT_LIGHT
#define UI_THEME_INITIAL_MODE UI_THEME_MODE_LIGHT
#else
#define UI_THEME_INITIAL_MODE UI_THEME_MODE_DARK
#endif

static ui_theme_mode_t s_mode = UI_THEME_INITIAL_MODE;

/*
 * The first palette is the existing dark UI. The second palette is its
 * light counterpart. Accent, warning, success and danger colors stay fixed.
 */
typedef enum {
    THEME_COLOR_BACKGROUND = 0,
    THEME_COLOR_PANEL,
    THEME_COLOR_CARD,
    THEME_COLOR_BORDER,
    THEME_COLOR_TEXT,
    THEME_COLOR_MUTED,
    THEME_COLOR_GRID,
    THEME_COLOR_GREEN,
    THEME_COLOR_BRIGHT_GREEN,
    THEME_COLOR_ACCENT,
    THEME_COLOR_WELCOME_BACKGROUND,
    THEME_COLOR_WELCOME_GRADIENT,
    THEME_COLOR_WELCOME_BORDER,
    THEME_COLOR_WELCOME_EYEBROW,
    THEME_COLOR_WELCOME_MUTED,
    THEME_COLOR_SIDEBAR_TOGGLE,
    THEME_COLOR_SIDEBAR_TOGGLE_GRADIENT,
    THEME_COLOR_COUNT
} theme_color_index_t;

/*
 * Keep gradients localized to the welcome banner and sidebar expander.
 * Light mode uses the requested pastel green-to-cyan pair. Semantic green
 * status colors also have darker light-theme variants for contrast on white.
 *
 * IMPORTANT: Every color across both palettes must remain unique after
 * RGB565 quantization. remap_palette_color() compares lv_color_t values,
 * which are only 16 bits in this project; distinct RGB888 values can compare
 * equal after quantization and cause an unrelated palette entry to be chosen.
 */
static const uint32_t s_dark_palette[THEME_COLOR_COUNT] = {
    UI_COLOR_BACKGROUND, /* background */
    UI_COLOR_PANEL,      /* panel */
    UI_COLOR_CARD,       /* card */
    UI_COLOR_BORDER,     /* border */
    UI_COLOR_TEXT,       /* text (kept RGB565-distinct from light background) */
    UI_COLOR_MUTED,      /* muted text */
    UI_COLOR_GRID,       /* chart grid */
    UI_COLOR_GREEN,      /* semantic success green */
    0x00FF00,            /* bright green status indicator */
    UI_COLOR_ACCENT,      /* primary accent */
    0x17413A, /* welcome gradient: green start #17413a */
    0x1C5A66, /* welcome gradient: cyan end #226d7c */
    0x3E7F75, /* welcome border */
    0xB6EAD5, /* welcome eyebrow text */
    0xB6D2CC, /* welcome secondary text */
    0x23574A, /* sidebar gradient: green start (RGB565-distinct) */
    0x1F596A  /* sidebar gradient: cyan end */
};

static const uint32_t s_light_palette[THEME_COLOR_COUNT] = {
    UI_ILI9341_LIGHT_BACKGROUND, /* background */
    UI_ILI9341_LIGHT_PANEL,      /* panel */
    0xFFFFFF, /* card */
    UI_ILI9341_LIGHT_BORDER,     /* border */
    0x172435, /* text */
    UI_ILI9341_LIGHT_MUTED,      /* muted text */
    UI_ILI9341_LIGHT_GRID,       /* chart grid */
    0x15803D, /* semantic success green */
    0x008800, /* bright green status indicator */
    0x0369A1, /* darker primary accent for light surfaces */
    0xC4EB8E, /* welcome gradient: green start */
    0x5AC2CB, /* welcome gradient: cyan end */
    0x31756C, /* welcome border */
    0x205B4F, /* welcome eyebrow text */
    0x164C50, /* welcome secondary text */
    0x39794B, /* sidebar gradient: green start */
    0x237E88  /* sidebar gradient: cyan end */
};

static lv_color_t theme_color_for(theme_color_index_t index)
{
    return lv_color_hex(s_mode == UI_THEME_MODE_DARK
                            ? s_dark_palette[index]
                            : s_light_palette[index]);
}

static void apply_default_lvgl_theme(void)
{
#if LV_USE_THEME_DEFAULT
    if (s_display == NULL) {
        return;
    }

    lv_theme_t *theme = lv_theme_default_init(
        s_display,
        lv_palette_main(LV_PALETTE_BLUE),
        lv_palette_main(LV_PALETTE_RED),
        s_mode == UI_THEME_MODE_DARK,
        UI_FONT_REGULAR(14));

    if (theme != NULL && lv_display_get_theme(s_display) != theme) {
        lv_display_set_theme(s_display, theme);
    }

#if LV_USE_TEXTAREA
    lv_theme_default_set_textarea_cursor_color(
        s_mode == UI_THEME_MODE_LIGHT ? lv_color_black() : lv_color_white());
#endif
#endif
}

static bool remap_palette_color(lv_color_t source, lv_color_t *target)
{
    for (size_t i = 0; i < THEME_COLOR_COUNT; ++i) {
        const lv_color_t dark_color = lv_color_hex(s_dark_palette[i]);
        const lv_color_t light_color = lv_color_hex(s_light_palette[i]);

        if (lv_color_eq(source, dark_color) || lv_color_eq(source, light_color)) {
            *target = theme_color_for((theme_color_index_t)i);
            return true;
        }
    }

    return false;
}

static void refresh_object_part(lv_obj_t *obj, lv_part_t part)
{
    lv_color_t mapped;

    lv_color_t current = lv_obj_get_style_bg_color(obj, part);
    if (lv_obj_get_style_bg_opa(obj, part) > LV_OPA_MIN &&
        remap_palette_color(current, &mapped) && !lv_color_eq(current, mapped)) {
        lv_obj_set_style_bg_color(obj, mapped, part);
    }

    /* Gradient colors are palette-backed too, so mode changes update both stops. */
    current = lv_obj_get_style_bg_grad_color(obj, part);
    if (remap_palette_color(current, &mapped) && !lv_color_eq(current, mapped)) {
        lv_obj_set_style_bg_grad_color(obj, mapped, part);
    }

    current = lv_obj_get_style_text_color(obj, part);
    if (remap_palette_color(current, &mapped) && !lv_color_eq(current, mapped)) {
        lv_obj_set_style_text_color(obj, mapped, part);
    }

    /* Recolor alpha-mask images (for example, the configuration pull tab)
     * with the active palette just like object backgrounds and text. */
    current = lv_obj_get_style_image_recolor(obj, part);
    if (lv_obj_get_style_image_recolor_opa(obj, part) > LV_OPA_MIN &&
        remap_palette_color(current, &mapped) && !lv_color_eq(current, mapped)) {
        lv_obj_set_style_image_recolor(obj, mapped, part);
    }

    current = lv_obj_get_style_border_color(obj, part);
    if (lv_obj_get_style_border_width(obj, part) > 0 &&
        remap_palette_color(current, &mapped) && !lv_color_eq(current, mapped)) {
        lv_obj_set_style_border_color(obj, mapped, part);
    }

    current = lv_obj_get_style_line_color(obj, part);
    if (lv_obj_get_style_line_width(obj, part) > 0 &&
        remap_palette_color(current, &mapped) && !lv_color_eq(current, mapped)) {
        lv_obj_set_style_line_color(obj, mapped, part);
    }
}

static void refresh_object_theme(lv_obj_t *obj)
{
#if LV_USE_KEYBOARD
    /* The keyboard helper updates only its outer background. Keep all other
     * keyboard styling, especially the light-boot key palette, untouched. */
    const bool is_keyboard = lv_obj_check_type(obj, &lv_keyboard_class);
    if (!is_keyboard) {
        refresh_object_part(obj, LV_PART_MAIN);
        refresh_object_part(obj, LV_PART_MAIN | LV_STATE_PRESSED);
    }
#else
    /* Every non-keyboard widget can carry a custom main-part palette color. */
    refresh_object_part(obj, LV_PART_MAIN);
    refresh_object_part(obj, LV_PART_MAIN | LV_STATE_PRESSED);
#endif

    /* Only query non-main selectors on widget classes that actually use them.
     * A keyboard may inherit button-matrix behavior, but its key colors are
     * intentionally excluded from palette remapping. */
#if LV_USE_BUTTONMATRIX
    if (lv_obj_check_type(obj, &lv_buttonmatrix_class)
#if LV_USE_KEYBOARD
        && !is_keyboard
#endif
       ) {
        refresh_object_part(obj, LV_PART_ITEMS);
        refresh_object_part(obj, LV_PART_ITEMS | LV_STATE_PRESSED);
        refresh_object_part(obj, LV_PART_ITEMS | LV_STATE_CHECKED);
        refresh_object_part(obj, LV_PART_ITEMS | LV_STATE_CHECKED | LV_STATE_PRESSED);
    }
#endif
#if LV_USE_CHART
    if (lv_obj_check_type(obj, &lv_chart_class)) {
        refresh_object_part(obj, LV_PART_ITEMS);
        refresh_object_part(obj, LV_PART_INDICATOR);
        refresh_object_part(obj, LV_PART_CURSOR);
    }
#endif
#if LV_USE_TABLE
    if (lv_obj_check_type(obj, &lv_table_class)) {
        refresh_object_part(obj, LV_PART_ITEMS);
        refresh_object_part(obj, LV_PART_ITEMS | LV_STATE_PRESSED);
        refresh_object_part(obj, LV_PART_ITEMS | LV_STATE_CHECKED);
        refresh_object_part(obj, LV_PART_ITEMS | LV_STATE_CHECKED | LV_STATE_PRESSED);
        refresh_object_part(obj, LV_PART_SCROLLBAR);
        refresh_object_part(obj, LV_PART_SCROLLBAR | LV_STATE_SCROLLED);
    }
#endif
#if LV_USE_CHECKBOX
    if (lv_obj_check_type(obj, &lv_checkbox_class)) {
        refresh_object_part(obj, LV_PART_INDICATOR);
        refresh_object_part(obj, LV_PART_INDICATOR | LV_STATE_PRESSED);
        refresh_object_part(obj, LV_PART_INDICATOR | LV_STATE_CHECKED);
    }
#endif
#if LV_USE_SWITCH
    if (lv_obj_check_type(obj, &lv_switch_class)) {
        refresh_object_part(obj, LV_PART_INDICATOR);
        refresh_object_part(obj, LV_PART_INDICATOR | LV_STATE_PRESSED);
        refresh_object_part(obj, LV_PART_INDICATOR | LV_STATE_CHECKED);
        refresh_object_part(obj, LV_PART_KNOB);
        refresh_object_part(obj, LV_PART_KNOB | LV_STATE_PRESSED);
    }
#endif
#if LV_USE_BAR
    if (lv_obj_check_type(obj, &lv_bar_class)) {
        refresh_object_part(obj, LV_PART_INDICATOR);
    }
#endif
#if LV_USE_SLIDER
    if (lv_obj_check_type(obj, &lv_slider_class)) {
        refresh_object_part(obj, LV_PART_INDICATOR);
        refresh_object_part(obj, LV_PART_INDICATOR | LV_STATE_PRESSED);
        refresh_object_part(obj, LV_PART_KNOB);
        refresh_object_part(obj, LV_PART_KNOB | LV_STATE_PRESSED);
    }
#endif
#if LV_USE_ARC
    if (lv_obj_check_type(obj, &lv_arc_class)) {
        refresh_object_part(obj, LV_PART_INDICATOR);
        refresh_object_part(obj, LV_PART_KNOB);
    }
#endif
#if LV_USE_SPINNER
    if (lv_obj_check_type(obj, &lv_spinner_class)) {
        refresh_object_part(obj, LV_PART_INDICATOR);
    }
#endif
#if LV_USE_TEXTAREA
    if (lv_obj_check_type(obj, &lv_textarea_class)) {
        refresh_object_part(obj, LV_PART_CURSOR);
        refresh_object_part(obj, LV_PART_SELECTED);
        refresh_object_part(obj, LV_PART_TEXTAREA_PLACEHOLDER);
        refresh_object_part(obj, LV_PART_SCROLLBAR);
        refresh_object_part(obj, LV_PART_SCROLLBAR | LV_STATE_SCROLLED);
    }
#endif
#if LV_USE_LABEL && LV_USE_TEXTAREA
    if (lv_obj_check_type(obj, &lv_label_class)) {
        lv_obj_t *parent = lv_obj_get_parent(obj);
        if (parent != NULL && lv_obj_check_type(parent, &lv_textarea_class)) {
            refresh_object_part(obj, LV_PART_SELECTED);
        }
    }
#endif
#if LV_USE_DROPDOWN
    if (lv_obj_check_type(obj, &lv_dropdown_class)) {
        refresh_object_part(obj, LV_PART_INDICATOR);
    }
    if (lv_obj_check_type(obj, &lv_dropdownlist_class)) {
        refresh_object_part(obj, LV_PART_SELECTED);
        refresh_object_part(obj, LV_PART_SELECTED | LV_STATE_CHECKED);
        refresh_object_part(obj, LV_PART_SELECTED | LV_STATE_PRESSED);
        refresh_object_part(obj, LV_PART_SCROLLBAR);
        refresh_object_part(obj, LV_PART_SCROLLBAR | LV_STATE_SCROLLED);
    }
#endif
#if LV_USE_ROLLER
    if (lv_obj_check_type(obj, &lv_roller_class)) {
        refresh_object_part(obj, LV_PART_SELECTED);
    }
#endif
#if LV_USE_LIST
    if (lv_obj_check_type(obj, &lv_list_class)) {
        refresh_object_part(obj, LV_PART_SCROLLBAR);
        refresh_object_part(obj, LV_PART_SCROLLBAR | LV_STATE_SCROLLED);
    }
#endif
}

static int16_t theme_page_root_find(const lv_obj_t *root)
{
    for (uint32_t index = 0U; index < UI_THEME_PAGE_ROOT_LIMIT; ++index) {
        if (s_page_roots[index].root == root) return (int16_t)index;
    }
    return -1;
}

static void theme_walk_object_delete_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_DELETE) return;
    ui_theme_walk_frame_t *frame =
        (ui_theme_walk_frame_t *)lv_event_get_user_data(event);
    if (frame != NULL) frame->object = NULL;
}

static void theme_walk_pop(void)
{
    if (s_refresh_stack_depth == 0U) return;
    ui_theme_walk_frame_t *frame =
        &s_refresh_stack[s_refresh_stack_depth - 1U];
    if (frame->object != NULL) {
        (void)lv_obj_remove_event_cb_with_user_data(
            frame->object, theme_walk_object_delete_cb, frame);
    }
    --s_refresh_stack_depth;
}

static void theme_walk_cancel(void)
{
    while (s_refresh_stack_depth > 0U) theme_walk_pop();
    if (s_refresh_timer != NULL) {
        lv_timer_delete(s_refresh_timer);
        s_refresh_timer = NULL;
    }
}

static void theme_walk_push(lv_obj_t *object)
{
    if (object == NULL || lv_obj_is_hidden(object)) return;

    const int16_t page_index = theme_page_root_find(object);
    if (page_index >= 0 &&
        s_page_roots[page_index].generation == s_walk_generation) {
        return;
    }

    if (s_refresh_stack_depth >= UI_THEME_WALK_STACK_DEPTH) {
        ESP_LOGW(TAG, "Theme refresh nesting exceeded %u levels; deeper objects skipped",
                 (unsigned)UI_THEME_WALK_STACK_DEPTH);
        return;
    }

    ui_theme_walk_frame_t *frame =
        &s_refresh_stack[s_refresh_stack_depth++];
    frame->object = object;
    frame->next_child = 0U;
    frame->self_processed = false;
    frame->page_root_index = page_index;
    lv_obj_add_event_cb(object, theme_walk_object_delete_cb,
                        LV_EVENT_DELETE, frame);
}

static void theme_refresh_timer_cb(lv_timer_t *timer)
{
    const uint32_t batch_started = lv_tick_get();
    uint32_t processed = 0U;

    while (s_refresh_stack_depth > 0U) {
        ui_theme_walk_frame_t *frame =
            &s_refresh_stack[s_refresh_stack_depth - 1U];
        lv_obj_t *object = frame->object;

        if (object == NULL || lv_obj_is_hidden(object)) {
            theme_walk_pop();
            continue;
        }

        if (!frame->self_processed) {
            frame->self_processed = true;
            refresh_object_theme(object);
            ++processed;
            ++s_walk_processed_objects;
        } else {
            const uint32_t child_count = lv_obj_get_child_count(object);
            if (frame->next_child < child_count) {
                lv_obj_t *child = lv_obj_get_child(
                    object, (int32_t)frame->next_child++);
                theme_walk_push(child);
            } else {
                if (frame->page_root_index >= 0 &&
                    s_page_roots[frame->page_root_index].root == object) {
                    s_page_roots[frame->page_root_index].generation =
                        s_walk_generation;
                }
                theme_walk_pop();
            }
        }

        if (processed >= UI_THEME_REFRESH_BATCH_OBJECTS ||
            (uint32_t)(lv_tick_get() - batch_started) >=
                UI_THEME_REFRESH_BATCH_MS) {
            break;
        }
    }

    if (s_refresh_stack_depth == 0U) {
        const uint32_t duration_ms =
            (uint32_t)(lv_tick_get() - s_walk_started_tick);
        s_refresh_timer = NULL;
        lv_timer_delete(timer);
        ESP_LOGI(TAG,
                 "Palette refresh complete: objects=%lu generation=%lu duration=%lu ms",
                 (unsigned long)s_walk_processed_objects,
                 (unsigned long)s_walk_generation,
                 (unsigned long)duration_ms);
    }
}

static void theme_refresh_schedule(void)
{
    theme_walk_cancel();

    s_walk_generation = s_theme_generation;
    s_walk_started_tick = lv_tick_get();
    s_walk_processed_objects = 0U;

    /* Push in reverse order so the active screen is processed before top layer. */
    theme_walk_push(lv_display_get_layer_top(s_display));
    theme_walk_push(lv_display_get_screen_active(s_display));

    if (s_refresh_stack_depth == 0U) return;

    s_refresh_timer = lv_timer_create(
        theme_refresh_timer_cb, UI_THEME_REFRESH_TIMER_MS, NULL);
    if (s_refresh_timer == NULL) {
        ESP_LOGE(TAG, "Could not create the incremental palette refresh timer");
        theme_walk_cancel();
        return;
    }
    lv_timer_ready(s_refresh_timer);
}

void ui_theme_init(lv_display_t *display)
{
    theme_walk_cancel();
    s_display = display;
    s_mode = UI_THEME_INITIAL_MODE;
    s_theme_generation = 1U;
    s_walk_generation = 0U;
    s_walk_processed_objects = 0U;
    for (uint32_t index = 0U; index < UI_THEME_PAGE_ROOT_LIMIT; ++index) {
        s_page_roots[index].root = NULL;
        s_page_roots[index].generation = 0U;
    }
    apply_default_lvgl_theme();
}

void ui_theme_register_page_root(lv_obj_t *root)
{
    if (root == NULL || theme_page_root_find(root) >= 0) return;

    for (uint32_t index = 0U; index < UI_THEME_PAGE_ROOT_LIMIT; ++index) {
        if (s_page_roots[index].root == NULL) {
            s_page_roots[index].root = root;
            /* Page builders use the original dark palette for fixed styles.
             * A light-mode page therefore needs one initial palette remap. */
            s_page_roots[index].generation =
                s_mode == UI_THEME_MODE_DARK ? s_theme_generation : 0U;
            return;
        }
    }

    ESP_LOGW(TAG, "Page-root registry is full; page will not be cached");
}

void ui_theme_mark_page_dirty(lv_obj_t *root)
{
    if (root == NULL) return;

    int16_t index = theme_page_root_find(root);
    if (index < 0) {
        ui_theme_register_page_root(root);
        index = theme_page_root_find(root);
    }
    if (index >= 0) s_page_roots[index].generation = 0U;
}

void ui_theme_set_mode(ui_theme_mode_t mode)
{
    if (mode != UI_THEME_MODE_LIGHT && mode != UI_THEME_MODE_DARK) {
        return;
    }

    if (s_mode == mode) return;
    s_mode = mode;
    ++s_theme_generation;
    if (s_theme_generation == 0U) {
        s_theme_generation = 1U;
        for (uint32_t index = 0U; index < UI_THEME_PAGE_ROOT_LIMIT; ++index) {
            s_page_roots[index].generation = 0U;
        }
    }
    /* Keep the LVGL default theme installed at boot. Reinitializing it on
     * palette switches would also replace its boot-selected button effects
     * (including the shadows intentionally retained in both color modes).
     * Recolor the visible page in bounded LVGL timer batches; hidden pages
     * stay dirty and are updated the next time they become visible. */
    ui_theme_refresh();
}

ui_theme_mode_t ui_theme_get_mode(void)
{
    return s_mode;
}

lv_color_t ui_theme_get_color(ui_theme_color_t color)
{
    if (color < UI_THEME_COLOR_BACKGROUND ||
        color > UI_THEME_COLOR_ACCENT) {
        return theme_color_for(THEME_COLOR_TEXT);
    }

    return theme_color_for((theme_color_index_t)color);
}

void ui_theme_apply_gradient(lv_obj_t *obj,
                             ui_theme_gradient_t gradient,
                             lv_style_selector_t selector)
{
    if (obj == NULL) {
        return;
    }

    theme_color_index_t start_color;
    theme_color_index_t end_color;

    switch (gradient) {
    case UI_THEME_GRADIENT_WELCOME:
        start_color = THEME_COLOR_WELCOME_BACKGROUND;
        end_color = THEME_COLOR_WELCOME_GRADIENT;
        break;
    case UI_THEME_GRADIENT_SIDEBAR_TOGGLE:
        start_color = THEME_COLOR_SIDEBAR_TOGGLE;
        end_color = THEME_COLOR_SIDEBAR_TOGGLE_GRADIENT;
        break;
    default:
        return;
    }

    lv_obj_set_style_bg_color(obj, theme_color_for(start_color), selector);
    lv_obj_set_style_bg_grad_color(obj, theme_color_for(end_color), selector);
    lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_HOR, selector);
    lv_obj_set_style_bg_main_stop(obj, 0, selector);
    lv_obj_set_style_bg_grad_stop(obj, 255, selector);
}

void ui_theme_refresh(void)
{
    if (s_display == NULL) {
        s_display = lv_display_get_default();
    }
    if (s_display == NULL) {
        return;
    }

#if LV_USE_THEME_DEFAULT && LV_USE_TEXTAREA
    /* The default theme owns one shared focused-textarea cursor style.
     * Update it once so every textarea receives the active project color. */
    lv_theme_default_set_textarea_cursor_color(
        s_mode == UI_THEME_MODE_LIGHT ? lv_color_black() : lv_color_white());
#endif

    /* Update registered components once, then walk the visible object tree
     * incrementally. Repeated navigation skips pages already mapped for this
     * theme generation, avoiding a multi-second synchronous traversal. */
    ui_components_refresh_theme();
    simple_ui_refresh_keyboard_theme();
    theme_refresh_schedule();
}
