#ifndef LVGL_UI_THEME_H
#define LVGL_UI_THEME_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_THEME_MODE_LIGHT = 0,
    UI_THEME_MODE_DARK
} ui_theme_mode_t;

typedef enum {
    UI_THEME_GRADIENT_WELCOME = 0,
    UI_THEME_GRADIENT_SIDEBAR_TOGGLE
} ui_theme_gradient_t;

/** Initialize the application theme for the selected display. */
void ui_theme_init(lv_display_t *display);

/** Switch the LVGL default theme and recolor the application's custom palette. */
void ui_theme_set_mode(ui_theme_mode_t mode);

/** Return the current theme mode. */
ui_theme_mode_t ui_theme_get_mode(void);

/** Apply a palette-backed horizontal two-color gradient to an existing UI block. */
void ui_theme_apply_gradient(lv_obj_t *obj,
                             ui_theme_gradient_t gradient,
                             lv_style_selector_t selector);

/** Reapply the current palette to active-screen and top-layer objects. */
void ui_theme_refresh(void);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_THEME_H */
