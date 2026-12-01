#ifndef LVGL_UI_LANGUAGE_H
#define LVGL_UI_LANGUAGE_H

#include <stdbool.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_LANGUAGE_ENGLISH = 0,
    UI_LANGUAGE_INDONESIAN = 1
} ui_language_t;

/** Load the persistent display language; English is used if unset/unavailable. */
void ui_language_init(void);

/** Return the active display language. */
ui_language_t ui_language_get(void);

/** Set the display language and persist it in the application's NVS namespace. */
bool ui_language_set(ui_language_t language);

/** Translate one exact user-facing label, preserving unknown/dynamic text. */
const char *ui_language_translate_text(const char *text);

/** Translate for one label, retaining English when the translated text will not fit. */
const char *ui_language_translate_label_text(lv_obj_t *label, const char *text);

/** Check whether a label contains dynamic user/device-provided content. */
bool ui_language_is_dynamic_label(const lv_obj_t *label);

/** Exclude user/device-provided content from automatic UI translation. */
void ui_language_mark_dynamic_label(lv_obj_t *label);

/** Translate labels on the active screen and display overlay layers. */
void ui_language_refresh(void);

/** Start the low-frequency refresh used to translate future dynamic status text. */
void ui_language_start_refresh(void);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_LANGUAGE_H */
