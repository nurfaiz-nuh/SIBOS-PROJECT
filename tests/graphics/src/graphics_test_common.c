#include "graphics_test_common.h"

#include "graphics_tests.h"

lv_obj_t *graphics_test_create_screen(lv_display_t *display, const char *title)
{
    if (display == NULL) return NULL;

    const int32_t width = lv_display_get_horizontal_resolution(display);
    const int32_t height = lv_display_get_vertical_resolution(display);

    lv_obj_t *screen = lv_obj_create(NULL);
    lv_obj_set_size(screen, width, height);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_border_width(screen, 0, 0);
    lv_obj_set_style_radius(screen, 0, 0);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x101820), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    /* Make inherited labels readable on the fixed dark test canvas. */
    lv_obj_set_style_text_color(
        screen, lv_color_hex(GRAPHICS_TEST_COLOR_TEXT), LV_PART_MAIN);

    lv_obj_t *heading = lv_label_create(screen);
    lv_label_set_text(heading, title != NULL ? title : "Graphics test");
    lv_obj_set_style_text_color(
        heading, lv_color_hex(GRAPHICS_TEST_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_align(heading, LV_ALIGN_TOP_MID, 0, 7);

    (void)height;
    return screen;
}

static void back_button_event(lv_event_t *event)
{
    (void)event;
    graphics_tests_show_menu();
}

void graphics_test_add_back_button(lv_obj_t *screen)
{
    if (screen == NULL) return;

    lv_obj_t *button = lv_button_create(screen);
    lv_obj_set_size(button, 86, 30);
    lv_obj_align(button, LV_ALIGN_BOTTOM_LEFT, 8, -6);
    lv_obj_add_event_cb(button, back_button_event, LV_EVENT_CLICKED, NULL);

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, "Back");
    lv_obj_set_style_text_color(
        label, lv_color_hex(GRAPHICS_TEST_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_center(label);
}
