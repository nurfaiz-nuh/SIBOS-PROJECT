#include "widgets/pull_tab.h"
#include "widgets/ui_fonts.h"

#include <stdint.h>

#include "esp_attr.h"

#include "widgets/ui_components.h"
#include "widgets/ui_theme.h"

#define PULL_TAB_WIDTH  72
#define PULL_TAB_HEIGHT 25
#define PULL_TAB_BOTTOM_CLEARANCE 3

static EXT_RAM_BSS_ATTR uint8_t s_pull_tab_mask[LV_CANVAS_BUF_SIZE(PULL_TAB_WIDTH,
                                                   PULL_TAB_HEIGHT, 8, 1)];
static EXT_RAM_BSS_ATTR uint8_t s_pull_tab_border_mask[LV_CANVAS_BUF_SIZE(PULL_TAB_WIDTH,
                                                          PULL_TAB_HEIGHT, 8, 1)];

static float pull_bezier_coordinate(float p0, float p1, float p2, float p3, float t)
{
    const float u = 1.0f - t;
    return (u * u * u * p0) +
           (3.0f * u * u * t * p1) +
           (3.0f * u * t * t * p2) +
           (t * t * t * p3);
}

static float pull_bezier_y_at_x(float x,
                                float x0, float y0,
                                float x1, float y1,
                                float x2, float y2,
                                float x3, float y3)
{
    float low = 0.0f;
    float high = 1.0f;

    for (int i = 0; i < 16; ++i) {
        const float t = (low + high) * 0.5f;
        if (pull_bezier_coordinate(x0, x1, x2, x3, t) < x) {
            low = t;
        } else {
            high = t;
        }
    }

    return pull_bezier_coordinate(y0, y1, y2, y3, (low + high) * 0.5f);
}

/* Original 220 x 34 cubic profile, scaled into the compact 72 x 25 handle. */
static float pull_tab_lower_edge_raw(float x)
{
    if (x < 55.0f || x > 165.0f) {
        return 4.0f;
    }
    if (x < 64.0f) {
        return pull_bezier_y_at_x(x, 55.0f, 4.0f, 55.0f, 4.0f,
                                  60.0f, 4.0f, 64.0f, 12.0f);
    }
    if (x < 84.0f) {
        return pull_bezier_y_at_x(x, 64.0f, 12.0f, 69.0f, 22.0f,
                                  74.0f, 30.0f, 84.0f, 30.0f);
    }
    if (x <= 136.0f) {
        return 30.0f;
    }
    if (x < 156.0f) {
        return pull_bezier_y_at_x(x, 136.0f, 30.0f, 146.0f, 30.0f,
                                  151.0f, 22.0f, 156.0f, 12.0f);
    }
    return pull_bezier_y_at_x(x, 156.0f, 12.0f, 160.0f, 4.0f,
                              165.0f, 4.0f, 165.0f, 4.0f);
}

/* Keep a small gap below the curve while retaining the top edge at y=0. */
static float pull_tab_lower_edge(float x)
{
    const float profile_height =
        (float)(PULL_TAB_HEIGHT - UI_BORDER_WIDTH - PULL_TAB_BOTTOM_CLEARANCE) *
        (34.0f / (float)PULL_TAB_HEIGHT);
    return (pull_tab_lower_edge_raw(x) - 4.0f) * (profile_height / 26.0f);
}

static bool pull_tab_source_inside(float x, float y)
{
    const float lower_edge = pull_tab_lower_edge(x);
    const float top_stroke_height = (34.0f / (float)PULL_TAB_HEIGHT) * (float)UI_BORDER_WIDTH;
    const bool top_stroke = y >= 0.0f && y <= top_stroke_height;
    const bool bump_fill = x >= 54.0f && x <= 166.0f &&
                           y >= 0.0f && y <= lower_edge + 1.0f;
    return top_stroke || bump_fill;
}

static void draw_pull_tab_border_mask(lv_obj_t *canvas)
{
    if (canvas == NULL) {
        return;
    }

    const float border_offset_x =
        (float)UI_BORDER_WIDTH * (220.0f / (float)PULL_TAB_WIDTH);
    const float border_offset_y =
        (float)UI_BORDER_WIDTH * (34.0f / (float)PULL_TAB_HEIGHT);

    for (int32_t y = 0; y < PULL_TAB_HEIGHT; ++y) {
        for (int32_t x = 0; x < PULL_TAB_WIDTH; ++x) {
            unsigned covered = 0;
            for (int sy = 0; sy < 4; ++sy) {
                const float sample_y = (float)y + ((float)sy + 0.5f) * 0.25f;
                const float source_y = sample_y * (34.0f / (float)PULL_TAB_HEIGHT);
                for (int sx = 0; sx < 4; ++sx) {
                    const float sample_x = (float)x + ((float)sx + 0.5f) * 0.25f;
                    const float source_x = sample_x * (220.0f / (float)PULL_TAB_WIDTH);
                    const bool inside = pull_tab_source_inside(source_x, source_y);
                    const bool edge = inside &&
                        (!pull_tab_source_inside(source_x - border_offset_x, source_y) ||
                         !pull_tab_source_inside(source_x + border_offset_x, source_y) ||
                         !pull_tab_source_inside(source_x, source_y - border_offset_y) ||
                         !pull_tab_source_inside(source_x, source_y + border_offset_y));
                    if (edge) {
                        ++covered;
                    }
                }
            }
            if (covered != 0) {
                const lv_opa_t opacity = (lv_opa_t)((covered * 255U + 8U) / 16U);
                lv_canvas_set_px(canvas, x, y, lv_color_white(), opacity);
            }
        }
    }
}

static void draw_pull_tab_mask(lv_obj_t *canvas)
{
    if (canvas == NULL) {
        return;
    }

    for (int32_t y = 0; y < PULL_TAB_HEIGHT; ++y) {
        for (int32_t x = 0; x < PULL_TAB_WIDTH; ++x) {
            unsigned covered = 0;

            for (int sy = 0; sy < 4; ++sy) {
                const float sample_y = (float)y + ((float)sy + 0.5f) * 0.25f;
                const float source_y = sample_y * (34.0f / (float)PULL_TAB_HEIGHT);

                for (int sx = 0; sx < 4; ++sx) {
                    const float sample_x = (float)x + ((float)sx + 0.5f) * 0.25f;
                    const float source_x = sample_x * (220.0f / (float)PULL_TAB_WIDTH);
                    const float lower_edge = pull_tab_lower_edge(source_x);

                    const float top_stroke_height = (34.0f / (float)PULL_TAB_HEIGHT) * (float)UI_BORDER_WIDTH;
                    const bool top_stroke = source_y >= 0.0f &&
                                             source_y <= top_stroke_height;
                    const bool bump_fill = source_x >= 54.0f && source_x <= 166.0f &&
                                           source_y >= 0.0f && source_y <= lower_edge + 1.0f;
                    if (top_stroke || bump_fill) {
                        ++covered;
                    }
                }
            }

            if (covered != 0) {
                const lv_opa_t opacity = (lv_opa_t)((covered * 255U + 8U) / 16U);
                lv_canvas_set_px(canvas, x, y, lv_color_white(), opacity);
            }
        }
    }
}

lv_obj_t *ui_pull_tab_create(lv_obj_t *parent)
{
    if (parent == NULL) {
        return NULL;
    }

    lv_obj_t *button = ui_pull_action_button_create(parent);
    lv_obj_set_size(button, PULL_TAB_WIDTH, PULL_TAB_HEIGHT);
    lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP,
                            LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(button, 0,
                                  LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(button, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(button, 0,
                                  LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_pad_all(button, 0, LV_PART_MAIN);
    lv_obj_set_scrollable(button, false);

    lv_obj_t *canvas = lv_canvas_create(button);
    lv_canvas_set_buffer(canvas, s_pull_tab_mask,
                         PULL_TAB_WIDTH, PULL_TAB_HEIGHT,
                         LV_COLOR_FORMAT_A8);
    lv_obj_set_size(canvas, PULL_TAB_WIDTH, PULL_TAB_HEIGHT);
    lv_obj_set_pos(canvas, 0, 0);
    lv_obj_set_style_bg_opa(canvas, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(canvas, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(canvas, 0, LV_PART_MAIN);
    lv_obj_set_style_image_recolor(canvas, lv_color_hex(UI_COLOR_CARD), LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(canvas, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_clickable(canvas, false);
    lv_obj_set_scrollable(canvas, false);
    draw_pull_tab_mask(canvas);

    /* Outline the custom curved tab, not the settings glyph. */
    lv_obj_t *outline = lv_canvas_create(button);
    lv_canvas_set_buffer(outline, s_pull_tab_border_mask,
                         PULL_TAB_WIDTH, PULL_TAB_HEIGHT,
                         LV_COLOR_FORMAT_A8);
    lv_obj_set_size(outline, PULL_TAB_WIDTH, PULL_TAB_HEIGHT);
    lv_obj_set_pos(outline, 0, 0);
    lv_obj_set_style_bg_opa(outline, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(outline, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(outline, 0, LV_PART_MAIN);
    lv_obj_set_style_image_recolor(outline,
                                   ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                   LV_PART_MAIN);
    lv_obj_set_style_image_recolor_opa(outline, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_clickable(outline, false);
    lv_obj_set_scrollable(outline, false);
    draw_pull_tab_border_mask(outline);

    lv_obj_t *gear = lv_label_create(button);
    lv_label_set_text(gear, LV_SYMBOL_SETTINGS);
    lv_obj_set_style_text_font(gear, UI_FONT_REGULAR(16), LV_PART_MAIN);
    lv_obj_set_style_text_color(gear, lv_color_hex(UI_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(gear, LV_ALIGN_CENTER, 0, -2);

    return button;
}
