#ifndef LVGL_UI_THEME_H
#define LVGL_UI_THEME_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Shared one-pixel keyline width used by the drawer and custom pull-tab outlines.
 * Change this value to tune both borders together. */
#define UI_BORDER_WIDTH 1U

typedef enum {
    UI_THEME_MODE_LIGHT = 0,
    UI_THEME_MODE_DARK
} ui_theme_mode_t;

typedef enum {
    UI_THEME_GRADIENT_WELCOME = 0,
    UI_THEME_GRADIENT_SIDEBAR_TOGGLE
} ui_theme_gradient_t;

typedef enum {
    UI_THEME_COLOR_BACKGROUND = 0,
    UI_THEME_COLOR_PANEL,
    UI_THEME_COLOR_CARD,
    UI_THEME_COLOR_BORDER,
    UI_THEME_COLOR_TEXT,
    UI_THEME_COLOR_MUTED,
    UI_THEME_COLOR_GRID,
    UI_THEME_COLOR_GREEN,
    UI_THEME_COLOR_BRIGHT_GREEN,
    UI_THEME_COLOR_ACCENT
} ui_theme_color_t;

/** Initialize the application theme for the selected display. */
void ui_theme_init(lv_display_t *display);

/** Switch the application palette without rebuilding LVGL's custom palette. */
void ui_theme_set_mode(ui_theme_mode_t mode);

/** Return the current theme mode. */
ui_theme_mode_t ui_theme_get_mode(void);

/** Return a semantic palette color for the currently active theme. */
lv_color_t ui_theme_get_color(ui_theme_color_t color);

/** Apply a palette-backed horizontal two-color gradient to an existing UI block. */
void ui_theme_apply_gradient(lv_obj_t *obj,
                             ui_theme_gradient_t gradient,
                             lv_style_selector_t selector);

/** Register a persistent page root so unchanged pages can skip theme traversal. */
void ui_theme_register_page_root(lv_obj_t *root);

/** Mark a page dirty after creating or replacing its child objects. */
void ui_theme_mark_page_dirty(lv_obj_t *root);

/** Reapply the current palette to visible active-screen and top-layer objects. */
void ui_theme_refresh(void);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_THEME_H */
