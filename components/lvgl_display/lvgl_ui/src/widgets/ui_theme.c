#include "widgets/ui_theme.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_theme_config.h"

#include "widgets/ui_components.h"
#include "widgets/insert_wifi.h"
#include "include/lvgl/themes/lv_theme_default.h"

#include <stdbool.h>
#include <stddef.h>

static lv_display_t *s_display;

#if SIBOS_CONFIG_SOURCE == SIBOS_CONFIG_SOURCE_MACROS
#if SIBOS_MACRO_UI_THEME_BOOT_MODE == 1
#define UI_THEME_INITIAL_MODE UI_THEME_MODE_LIGHT
#else
#define UI_THEME_INITIAL_MODE UI_THEME_MODE_DARK
#endif
#else
/* Non-macro presets retain the normal dark startup behavior. */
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

static void refresh_object_tree(lv_obj_t *obj)
{
    /* Hidden pages are refreshed when navigation makes them visible. */
    if (obj == NULL || lv_obj_is_hidden(obj)) {
        return;
    }

    /* Include pressed-state styles so the sidebar toggle stays themed while touched. */
    refresh_object_part(obj, LV_PART_MAIN);
    refresh_object_part(obj, LV_PART_MAIN | LV_STATE_PRESSED);
    refresh_object_part(obj, LV_PART_ITEMS);
    refresh_object_part(obj, LV_PART_ITEMS | LV_STATE_PRESSED);
    refresh_object_part(obj, LV_PART_ITEMS | LV_STATE_CHECKED);
    refresh_object_part(obj, LV_PART_ITEMS | LV_STATE_CHECKED | LV_STATE_PRESSED);
    /* Dedicated LVGL parts used by switches, text areas and selections. */
    refresh_object_part(obj, LV_PART_INDICATOR);
    refresh_object_part(obj, LV_PART_INDICATOR | LV_STATE_PRESSED);
    refresh_object_part(obj, LV_PART_INDICATOR | LV_STATE_CHECKED);
    refresh_object_part(obj, LV_PART_KNOB);
    refresh_object_part(obj, LV_PART_KNOB | LV_STATE_PRESSED);
    refresh_object_part(obj, LV_PART_CURSOR);
    refresh_object_part(obj, LV_PART_SELECTED);
    refresh_object_part(obj, LV_PART_TEXTAREA_PLACEHOLDER);

    const uint32_t child_count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < child_count; ++i) {
        refresh_object_tree(lv_obj_get_child(obj, (int32_t)i));
    }
}

void ui_theme_init(lv_display_t *display)
{
    s_display = display;
    s_mode = UI_THEME_INITIAL_MODE;
    apply_default_lvgl_theme();
}

void ui_theme_set_mode(ui_theme_mode_t mode)
{
    if (mode != UI_THEME_MODE_LIGHT && mode != UI_THEME_MODE_DARK) {
        return;
    }

    if (s_mode == mode) return;
    s_mode = mode;
    /* Keep the default theme installed once; rebuilding it recursively
     * refreshes every LVGL object and can stall Core 1 for seconds. */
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

    refresh_object_tree(lv_display_get_screen_active(s_display));
    refresh_object_tree(lv_display_get_layer_top(s_display));

    /* Refresh non-style LVGL colors as well as object style properties. */
    ui_components_refresh_theme();

    /* Keep the Wi-Fi keyboard's high-contrast key palette after remapping. */
    simple_ui_refresh_keyboard_theme();
}
