#include <stddef.h>
#include "custom_fonts.h"

LV_FONT_DECLARE(material_symbols_weather_20);
LV_FONT_DECLARE(material_symbols_humidity_20);
LV_FONT_DECLARE(material_symbols_terminal_20);
LV_FONT_DECLARE(material_symbols_sidebar_20);
LV_FONT_DECLARE(material_symbols_folder_open_20);
LV_FONT_DECLARE(material_symbols_memory_20);
LV_FONT_DECLARE(terminal_monospace_09);

LV_FONT_DECLARE(inter_08_400);
LV_FONT_DECLARE(inter_08_500);
LV_FONT_DECLARE(inter_08_600);
LV_FONT_DECLARE(inter_08_700);
LV_FONT_DECLARE(inter_10_400);
LV_FONT_DECLARE(inter_10_500);
LV_FONT_DECLARE(inter_10_600);
LV_FONT_DECLARE(inter_10_700);
LV_FONT_DECLARE(inter_12_400);
LV_FONT_DECLARE(inter_12_500);
LV_FONT_DECLARE(inter_12_600);
LV_FONT_DECLARE(inter_12_700);
LV_FONT_DECLARE(inter_14_400);
LV_FONT_DECLARE(inter_14_500);
LV_FONT_DECLARE(inter_14_600);
LV_FONT_DECLARE(inter_14_700);
LV_FONT_DECLARE(inter_16_400);
LV_FONT_DECLARE(inter_16_500);
LV_FONT_DECLARE(inter_16_600);
LV_FONT_DECLARE(inter_16_700);
LV_FONT_DECLARE(inter_20_400);
LV_FONT_DECLARE(inter_20_500);
LV_FONT_DECLARE(inter_20_600);
LV_FONT_DECLARE(inter_20_700);
LV_FONT_DECLARE(inter_24_400);
LV_FONT_DECLARE(inter_24_500);
LV_FONT_DECLARE(inter_24_600);
LV_FONT_DECLARE(inter_24_700);

typedef struct {
    uint8_t size_px;
    const lv_font_t *weights[4];
} custom_font_size_entry_t;

static const custom_font_size_entry_t s_fonts[] = {
    { 8, { &inter_08_400, &inter_08_500, &inter_08_600, &inter_08_700 } },
    { 10, { &inter_10_400, &inter_10_500, &inter_10_600, &inter_10_700 } },
    { 12, { &inter_12_400, &inter_12_500, &inter_12_600, &inter_12_700 } },
    { 14, { &inter_14_400, &inter_14_500, &inter_14_600, &inter_14_700 } },
    { 16, { &inter_16_400, &inter_16_500, &inter_16_600, &inter_16_700 } },
    { 20, { &inter_20_400, &inter_20_500, &inter_20_600, &inter_20_700 } },
    { 24, { &inter_24_400, &inter_24_500, &inter_24_600, &inter_24_700 } },
};

const lv_font_t *custom_font_get(uint8_t size_px, custom_font_weight_t weight)
{
    uint8_t weight_index;
    switch (weight) {
    case CUSTOM_FONT_WEIGHT_REGULAR: weight_index = 0; break;
    case CUSTOM_FONT_WEIGHT_MEDIUM: weight_index = 1; break;
    case CUSTOM_FONT_WEIGHT_SEMIBOLD: weight_index = 2; break;
    case CUSTOM_FONT_WEIGHT_BOLD: weight_index = 3; break;
    default: return NULL;
    }

    for (size_t i = 0; i < (sizeof(s_fonts) / sizeof(s_fonts[0])); ++i) {
        if (s_fonts[i].size_px == size_px) {
            return s_fonts[i].weights[weight_index];
        }
    }

    return NULL;
}

const lv_font_t *custom_font_get_material_weather(void)
{
    return &material_symbols_weather_20;
}

const lv_font_t *custom_font_get_material_humidity(void)
{
    return &material_symbols_humidity_20;
}

const lv_font_t *custom_font_get_material_terminal(void)
{
    return &material_symbols_terminal_20;
}

const lv_font_t *custom_font_get_material_sidebar(void)
{
    return &material_symbols_sidebar_20;
}

const lv_font_t *custom_font_get_material_folder_open(void)
{
    return &material_symbols_folder_open_20;
}

const lv_font_t *custom_font_get_material_memory(void)
{
    return &material_symbols_memory_20;
}

const lv_font_t *custom_font_get_terminal_monospace(void)
{
    return &terminal_monospace_09;
}
