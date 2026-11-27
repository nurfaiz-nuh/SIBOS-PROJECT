#include "color_test.h"

#include "graphics_test_common.h"
#include "esp_log.h"

static const char *TAG = "color_test";

typedef struct {
    uint32_t rgb;
    const char *name;
} color_bar_t;

esp_err_t color_test_start(lv_display_t *display)
{
    if (display == NULL) return ESP_ERR_INVALID_ARG;

    static const color_bar_t bars[] = {
        {0xFF0000, "RED"},
        {0x00FF00, "GREEN"},
        {0x0000FF, "BLUE"},
        {0xFFFFFF, "WHITE"},
        {0x808080, "GRAY"},
        {0x000000, "BLACK"},
        {0x00FFFF, "CYAN"},
        {0xFF00FF, "MAGENTA"},
        {0xFFFF00, "YELLOW"},
    };

    const int32_t width = lv_display_get_horizontal_resolution(display);
    const int32_t height = lv_display_get_vertical_resolution(display);
    const int32_t top = 28;
    const int32_t bottom = 38;
    const int32_t usable_height = (height > top + bottom)
                                     ? height - top - bottom
                                     : height;
    const int32_t row_height = usable_height / (int32_t)(sizeof(bars) / sizeof(bars[0]));

    lv_obj_t *screen = graphics_test_create_screen(display, "RGB565 color test");
    if (screen == NULL) return ESP_ERR_NO_MEM;

    for (size_t i = 0; i < sizeof(bars) / sizeof(bars[0]); ++i) {
        const int32_t y = top + (int32_t)i * row_height;
        const int32_t h = (i == (sizeof(bars) / sizeof(bars[0]) - 1))
                              ? height - bottom - y
                              : row_height;

        lv_obj_t *bar = lv_obj_create(screen);
        lv_obj_set_size(bar, width, h);
        lv_obj_set_pos(bar, 0, y);
        lv_obj_set_style_radius(bar, 0, 0);
        lv_obj_set_style_border_width(bar, 0, 0);
        lv_obj_set_style_pad_all(bar, 0, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(bars[i].rgb), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);

        lv_obj_t *label = lv_label_create(bar);
        lv_label_set_text(label, bars[i].name);
        lv_obj_set_style_text_color(label,
                                    (bars[i].rgb == 0xFFFFFF ||
                                     bars[i].rgb == 0xFFFF00 ||
                                     bars[i].rgb == 0x00FF00)
                                        ? lv_color_hex(0x101010)
                                        : lv_color_hex(0xFFFFFF),
                                    0);
        lv_obj_center(label);
    }

    graphics_test_add_back_button(screen);
    lv_screen_load(screen);

    ESP_LOGI(TAG, "RGB565 color bars loaded using display resolution %ldx%ld",
             (long)width, (long)height);
    return ESP_OK;
}
