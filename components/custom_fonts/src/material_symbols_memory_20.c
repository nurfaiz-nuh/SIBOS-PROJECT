/*******************************************************************************
 * Size: 20 px
 * Bpp: 4
 * Opts: --font components/custom_fonts/assets/MaterialSymbolsRounded-memory-20-700-filled.ttf --range 0xE322 --size 20 --bpp 4 --no-compress --format lvgl --lv-font-name material_symbols_memory_20 --lv-include lvgl.h --output components/custom_fonts/src/material_symbols_memory_20.c
 ******************************************************************************/

#ifdef LV_LVGL_H_INCLUDE_SIMPLE
#include "lvgl.h"
#else
#include "lvgl.h"
#endif

#ifndef MATERIAL_SYMBOLS_MEMORY_20
#define MATERIAL_SYMBOLS_MEMORY_20 1
#endif

#if MATERIAL_SYMBOLS_MEMORY_20

/*-----------------
 *    BITMAPS
 *----------------*/

/*Store the image of the glyphs*/
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {
    /* U+E322 "" */
    0x0, 0x0, 0x7, 0x90, 0x6, 0xa0, 0x0, 0x0,
    0x0, 0x0, 0x0, 0xcf, 0x0, 0xbf, 0x10, 0x0,
    0x0, 0x0, 0x1, 0x6e, 0xf8, 0x8d, 0xf7, 0x20,
    0x0, 0x0, 0x1, 0xef, 0xff, 0xff, 0xff, 0xff,
    0x30, 0x0, 0x0, 0x7f, 0xff, 0xff, 0xff, 0xff,
    0xfa, 0x0, 0x7, 0xce, 0xfe, 0x0, 0x0, 0x0,
    0xaf, 0xfd, 0x90, 0x7d, 0xef, 0xe0, 0x7f, 0xfa,
    0xa, 0xff, 0xda, 0x0, 0x8, 0xfe, 0xd, 0xff,
    0xf0, 0xaf, 0xc0, 0x0, 0x0, 0x8f, 0xe0, 0xdf,
    0xff, 0xa, 0xfc, 0x0, 0x7, 0xde, 0xfe, 0x8,
    0xff, 0xa0, 0xaf, 0xfd, 0xa0, 0x7c, 0xef, 0xe0,
    0x0, 0x0, 0xa, 0xff, 0xd9, 0x0, 0x7, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xa0, 0x0, 0x0, 0x1e,
    0xff, 0xff, 0xff, 0xff, 0xf4, 0x0, 0x0, 0x0,
    0x16, 0xef, 0x88, 0xdf, 0x72, 0x0, 0x0, 0x0,
    0x0, 0xc, 0xf0, 0xb, 0xf1, 0x0, 0x0, 0x0,
    0x0, 0x0, 0x79, 0x0, 0x6a, 0x0, 0x0, 0x0
};


/*---------------------
 *  GLYPH DESCRIPTION
 *--------------------*/

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {
    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id = 0 reserved */,
    {.bitmap_index = 0, .adv_w = 320, .box_w = 17, .box_h = 16, .ofs_x = 2, .ofs_y = 2}
};

/*---------------------
 *  CHARACTER MAPPING
 *--------------------*/



/*Collect the unicode lists and glyph_id offsets*/
static const lv_font_fmt_txt_cmap_t cmaps[] =
{
    {
        .range_start = 58146, .range_length = 1, .glyph_id_start = 1,
        .unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0, .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY
    }
};



/*--------------------
 *  ALL CUSTOM DATA
 *--------------------*/

#if LVGL_VERSION_MAJOR == 8
/*Store all the custom data of the font*/
static  lv_font_fmt_txt_glyph_cache_t cache;
#endif

#if LVGL_VERSION_MAJOR >= 8
static const lv_font_fmt_txt_dsc_t font_dsc = {
#else
static lv_font_fmt_txt_dsc_t font_dsc = {
#endif
    .glyph_bitmap = glyph_bitmap,
    .glyph_dsc = glyph_dsc,
    .cmaps = cmaps,
    .kern_dsc = NULL,
    .kern_scale = 0,
    .cmap_num = 1,
    .bpp = 4,
    .kern_classes = 0,
    .bitmap_format = 0,
#if LVGL_VERSION_MAJOR == 8
    .cache = &cache
#endif
};



/*-----------------
 *  PUBLIC FONT
 *----------------*/

/*Initialize a public general font descriptor*/
#if LVGL_VERSION_MAJOR >= 8
const lv_font_t material_symbols_memory_20 = {
#else
lv_font_t material_symbols_memory_20 = {
#endif
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,    /*Function pointer to get glyph's data*/
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,    /*Function pointer to get glyph's bitmap*/
    .line_height = 16,          /*The maximum line height required by the font*/
    .base_line = -2,             /*Baseline measured from the bottom of the line*/
#if !(LVGL_VERSION_MAJOR == 6 && LVGL_VERSION_MINOR == 0)
    .subpx = LV_FONT_SUBPX_NONE,
#endif
#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8
    .underline_position = 0,
    .underline_thickness = 0,
#endif
    .dsc = &font_dsc,          /*The custom font data. Will be accessed by `get_glyph_bitmap/dsc` */
#if LV_VERSION_CHECK(8, 2, 0) || LVGL_VERSION_MAJOR >= 9
    .fallback = NULL,
#endif
    .user_data = NULL,
};



#endif /*#if MATERIAL_SYMBOLS_MEMORY_20*/

