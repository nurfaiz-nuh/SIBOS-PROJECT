#pragma once

#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CUSTOM_FONT_WEIGHT_REGULAR = 400,
    CUSTOM_FONT_WEIGHT_MEDIUM = 500,
    CUSTOM_FONT_WEIGHT_SEMIBOLD = 600,
    CUSTOM_FONT_WEIGHT_BOLD = 700,
} custom_font_weight_t;

/** Return an exact Inter size/weight variant, or NULL when unavailable. */
const lv_font_t *custom_font_get(uint8_t size_px, custom_font_weight_t weight);
const lv_font_t *custom_font_get_material_weather(void);
const lv_font_t *custom_font_get_material_humidity(void);
const lv_font_t *custom_font_get_material_terminal(void);
const lv_font_t *custom_font_get_material_sidebar(void);
const lv_font_t *custom_font_get_material_folder_open(void);
const lv_font_t *custom_font_get_material_memory(void);
const lv_font_t *custom_font_get_terminal_monospace(void);

#ifdef __cplusplus
}
#endif
