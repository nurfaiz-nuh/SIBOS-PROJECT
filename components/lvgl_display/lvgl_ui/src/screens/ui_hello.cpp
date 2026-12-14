#include "screens/ui_hello.h"
#include "widgets/top_panel.h"
#include "widgets/ui_fonts.h"

void ui_hello_create(void)
{
    lv_obj_t *screen = lv_screen_active();

    lv_obj_set_style_bg_color(screen, lv_color_hex(0x101820), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);

    lv_obj_t *title = lv_label_create(screen);
    lv_label_set_text(title, "Hello, LVGL!");
    lv_obj_set_style_text_color(title, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, UI_FONT_BOLD(24), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -16);

    lv_obj_t *subtitle = lv_label_create(screen);
    lv_label_set_text(subtitle, "lvgl_wifi display port");
    lv_obj_set_style_text_color(subtitle, lv_color_hex(0x8FB8DE), LV_PART_MAIN);
    lv_obj_set_style_text_font(subtitle, UI_FONT_REGULAR(12), LV_PART_MAIN);
    lv_obj_align(subtitle, LV_ALIGN_CENTER, 0, 18);

    top_panel_init(screen);
    lv_screen_load(screen);
}
