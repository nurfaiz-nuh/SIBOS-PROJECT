
#ifndef KEYBOARD_UI_H
#define KEYBOARD_UI_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Create a simple UI containing a textbox
 * and an initially hidden on-screen keyboard.
 *
 * @param parent Parent LVGL object.
 *               Pass NULL to use the active screen.
 */
void simple_ui_create(lv_obj_t *parent);

/**
 * Get the upper textbox object.
 */
lv_obj_t *simple_ui_get_textarea(void);

/**
 * Get the bottom textbox object
 */
lv_obj_t *simple_ui_get_password_textarea(void);

#ifdef __cplusplus
}
#endif

#endif /* KEYBOARD_UI_H */
