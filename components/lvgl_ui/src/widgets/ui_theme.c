#include "widgets/ui_theme.h"

#include "widgets/ui_components.h"

#include <stdbool.h>
#include <stddef.h>

static lv_display_t *s_display;
static ui_theme_mode_t s_mode = UI_THEME_MODE_DARK;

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
    THEME_COLOR_WELCOME_BACKGROUND,
    THEME_COLOR_WELCOME_BORDER,
    THEME_COLOR_WELCOME_EYEBROW,
    THEME_COLOR_SIDEBAR_TOGGLE,
    THEME_COLOR_COUNT
} theme_color_index_t;

static const uint32_t s_dark_palette[THEME_COLOR_COUNT] = {
    0x0B1220, /* background */
    0x142033, /* panel */
    0x192A40, /* card */
    0x2B3E56, /* border */
    0xF3F7FC, /* text */
    0x91A5BC, /* muted text */
    0x31445C, /* chart grid */
    0x12324A, /* welcome card background */
    0x24516C, /* welcome card border */
    0x9BDCF5, /* welcome card eyebrow text */
    0x075985  /* sidebar expand button  */
};

static const uint32_t s_light_palette[THEME_COLOR_COUNT] = {
    0xF4F7FB, /* background */
    0xE8EEF5, /* panel */
    0xFFFFFF, /* card */
    0xC9D4E0, /* border */
    0x172435, /* text */
    0x64748B, /* muted text */
    0xD5DEE8, /* chart grid */
    0xE2EFF8, /* welcome card background */
    0xB8D2E5, /* welcome card border */
    0x0369A1, /* welcome card eyebrow text */
    0xDCEAF5  /* sidebar expand button */
};

static lv_color_t theme_color_for(uint32_t dark_color, uint32_t light_color)
{
    return lv_color_hex(s_mode == UI_THEME_MODE_DARK ? dark_color : light_color);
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
        LV_FONT_DEFAULT);

    if (theme != NULL && lv_display_get_theme(s_display) != theme) {
        lv_display_set_theme(s_display, theme);
    }
#endif
}

static bool remap_palette_color(lv_color_t source, lv_color_t *target)
{
    for (size_t i = 0; i < THEME_COLOR_COUNT; ++i) {
        const lv_color_t dark_color = lv_color_hex(s_dark_palette[i]);
        const lv_color_t light_color = lv_color_hex(s_light_palette[i]);

        if (lv_color_eq(source, dark_color) || lv_color_eq(source, light_color)) {
            *target = theme_color_for(s_dark_palette[i], s_light_palette[i]);
            return true;
        }
    }

    return false;
}

static void refresh_object_part(lv_obj_t *obj, lv_part_t part)
{
    lv_color_t mapped;

    if (lv_obj_get_style_bg_opa(obj, part) > LV_OPA_MIN &&
        remap_palette_color(lv_obj_get_style_bg_color(obj, part), &mapped)) {
        lv_obj_set_style_bg_color(obj, mapped, part);
    }

    if (remap_palette_color(lv_obj_get_style_text_color(obj, part), &mapped)) {
        lv_obj_set_style_text_color(obj, mapped, part);
    }

    if (lv_obj_get_style_border_width(obj, part) > 0 &&
        remap_palette_color(lv_obj_get_style_border_color(obj, part), &mapped)) {
        lv_obj_set_style_border_color(obj, mapped, part);
    }

    if (lv_obj_get_style_line_width(obj, part) > 0 &&
        remap_palette_color(lv_obj_get_style_line_color(obj, part), &mapped)) {
        lv_obj_set_style_line_color(obj, mapped, part);
    }
}

static void refresh_object_tree(lv_obj_t *obj)
{
    if (obj == NULL) {
        return;
    }

    /* Include pressed-state styles so the sidebar toggle stays themed while touched. */
    refresh_object_part(obj, LV_PART_MAIN);
    refresh_object_part(obj, LV_PART_MAIN | LV_STATE_PRESSED);

    const uint32_t child_count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < child_count; ++i) {
        refresh_object_tree(lv_obj_get_child(obj, (int32_t)i));
    }
}

void ui_theme_init(lv_display_t *display)
{
    s_display = display;
    s_mode = UI_THEME_MODE_DARK;
    apply_default_lvgl_theme();
}

void ui_theme_set_mode(ui_theme_mode_t mode)
{
    if (mode != UI_THEME_MODE_LIGHT && mode != UI_THEME_MODE_DARK) {
        return;
    }

    s_mode = mode;
    apply_default_lvgl_theme();
    ui_theme_refresh();
}

ui_theme_mode_t ui_theme_get_mode(void)
{
    return s_mode;
}

void ui_theme_refresh(void)
{
    if (s_display == NULL) {
        s_display = lv_display_get_default();
    }
    if (s_display == NULL) {
        return;
    }

    refresh_object_tree(lv_display_get_screen_active(s_display));
    refresh_object_tree(lv_display_get_layer_top(s_display));
}
