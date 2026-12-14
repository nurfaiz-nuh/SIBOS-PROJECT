#include "font_test.h"

#include <stdio.h>

#include "custom_fonts.h"
#include "graphics_test_common.h"
#include "graphics_tests.h"

static void font_test_back_event(lv_event_t *event)
{
    (void)event;
    graphics_tests_show_menu();
}

static lv_obj_t *create_text(lv_obj_t *parent, const char *text,
                             const lv_font_t *font, int32_t x, int32_t y,
                             int32_t width, lv_color_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_width(label, width);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
    return label;
}

esp_err_t font_test_start(lv_display_t *display)
{
    if (display == NULL) return ESP_ERR_INVALID_ARG;

    lv_obj_t *screen = graphics_test_create_screen(display, "Inter font comparison");
    if (screen == NULL) return ESP_ERR_NO_MEM;

    const lv_color_t text_color = lv_color_hex(GRAPHICS_TEST_COLOR_TEXT);
    const lv_color_t muted_color = lv_color_hex(GRAPHICS_TEST_COLOR_SECONDARY);

    /* Use Inter for the screen title too; the common helper creates it first. */
    lv_obj_t *heading = lv_obj_get_child(screen, 0);
    if (heading != NULL) {
        lv_obj_set_style_text_font(
            heading, custom_font_get(14, CUSTOM_FONT_WEIGHT_SEMIBOLD), 0);
        lv_obj_set_style_text_color(heading, text_color, 0);
    }

    const int32_t columns[] = { 38, 108, 178, 248 };
    const int32_t rows[] = { 45, 63, 81, 100, 120, 142, 167 };
    const uint8_t sizes[] = { 8, 10, 12, 14, 16, 20, 24 };
    const custom_font_weight_t weights[] = {
        CUSTOM_FONT_WEIGHT_REGULAR,
        CUSTOM_FONT_WEIGHT_MEDIUM,
        CUSTOM_FONT_WEIGHT_SEMIBOLD,
        CUSTOM_FONT_WEIGHT_BOLD,
    };
    const char *weight_labels[] = { "400", "500", "600", "700" };

    for (size_t column = 0; column < 4; ++column) {
        create_text(screen, weight_labels[column],
                    custom_font_get(10, CUSTOM_FONT_WEIGHT_MEDIUM),
                    columns[column], 28, 66, muted_color);
    }

    for (size_t row = 0; row < (sizeof(sizes) / sizeof(sizes[0])); ++row) {
        char size_label[8];
        (void)snprintf(size_label, sizeof(size_label), "%u px", (unsigned)sizes[row]);
        create_text(screen, size_label,
                    custom_font_get(10, CUSTOM_FONT_WEIGHT_REGULAR),
                    2, rows[row], 35, muted_color);

        for (size_t column = 0; column < 4; ++column) {
            const lv_font_t *font = custom_font_get(sizes[row], weights[column]);
            if (font == NULL) return ESP_ERR_NOT_FOUND;
            create_text(screen, "Ag09", font, columns[column], rows[row],
                        68, text_color);
        }
    }

    lv_obj_t *back = lv_button_create(screen);
    lv_obj_set_size(back, 68, 25);
    lv_obj_align(back, LV_ALIGN_BOTTOM_RIGHT, -7, -6);
    lv_obj_add_event_cb(back, font_test_back_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *back_label = lv_label_create(back);
    lv_label_set_text(back_label, "Back");
    lv_obj_set_style_text_font(
        back_label, custom_font_get(10, CUSTOM_FONT_WEIGHT_MEDIUM), 0);
    lv_obj_set_style_text_color(back_label, text_color, LV_PART_MAIN);
    lv_obj_center(back_label);

    lv_screen_load(screen);
    return ESP_OK;
}
