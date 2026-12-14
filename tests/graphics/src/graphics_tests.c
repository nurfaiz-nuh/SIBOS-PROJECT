#include "graphics_tests.h"

#include <stdint.h>

#include "project_config.h"
#include "esp_log.h"

#include "graphics_test_common.h"

#if SIBOS_CFG_GRAPHICS_TESTS_COLOR
#include "color_test.h"
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_GRAYSCALE
#include "grayscale_test.h"
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_DARK_GRAYSCALE
#include "dark_grayscale_test.h"
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_CURSOR
#include "cursor_test.h"
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_ENABLE
#include "font_test.h"
#endif

static const char *TAG = "graphics_tests";
static lv_display_t *s_display;
static lv_obj_t *s_menu;

#if SIBOS_CFG_GRAPHICS_TESTS_COLOR || SIBOS_CFG_GRAPHICS_TESTS_GRAYSCALE || SIBOS_CFG_GRAPHICS_TESTS_CURSOR || SIBOS_CFG_GRAPHICS_TESTS_DARK_GRAYSCALE || SIBOS_CFG_GRAPHICS_TESTS_ENABLE
typedef enum {
    GRAPHICS_TEST_COLOR = 1,
    GRAPHICS_TEST_GRAYSCALE,
    GRAPHICS_TEST_DARK_GRAYSCALE,
    GRAPHICS_TEST_CURSOR,
    GRAPHICS_TEST_FONTS,
} graphics_test_id_t;

static void launch_test_event(lv_event_t *event)
{
    const graphics_test_id_t test_id =
        (graphics_test_id_t)(intptr_t)lv_event_get_user_data(event);

    if (s_display == NULL) return;

    switch (test_id) {
#if SIBOS_CFG_GRAPHICS_TESTS_COLOR
    case GRAPHICS_TEST_COLOR:
        (void)color_test_start(s_display);
        break;
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_GRAYSCALE
    case GRAPHICS_TEST_GRAYSCALE:
        (void)grayscale_test_start(s_display);
        break;
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_DARK_GRAYSCALE
    case GRAPHICS_TEST_DARK_GRAYSCALE:
        (void)dark_grayscale_test_start(s_display);
        break;
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_CURSOR
    case GRAPHICS_TEST_CURSOR:
        (void)cursor_test_start(s_display);
        break;
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_ENABLE
    case GRAPHICS_TEST_FONTS:
        (void)font_test_start(s_display);
        break;
#endif
    default:
        ESP_LOGW(TAG, "Requested graphics test is not enabled");
        break;
    }
}

static void add_menu_button(const char *caption, graphics_test_id_t id,
                            int32_t y, int32_t width)
{
    lv_obj_t *button = lv_button_create(s_menu);
    lv_obj_set_size(button, width, 32);
    lv_obj_align(button, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_add_event_cb(button, launch_test_event, LV_EVENT_CLICKED,
                        (void *)(intptr_t)id);

    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, caption);
    lv_obj_set_style_text_color(
        label, lv_color_hex(GRAPHICS_TEST_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_center(label);
}
#endif

esp_err_t graphics_tests_start(lv_display_t *display)
{
    if (display == NULL) return ESP_ERR_INVALID_ARG;

#if !(SIBOS_CFG_GRAPHICS_TESTS_COLOR || SIBOS_CFG_GRAPHICS_TESTS_GRAYSCALE || SIBOS_CFG_GRAPHICS_TESTS_CURSOR || SIBOS_CFG_GRAPHICS_TESTS_DARK_GRAYSCALE || SIBOS_CFG_GRAPHICS_TESTS_ENABLE)
    ESP_LOGW(TAG, "No graphics test is selected in menuconfig");
    return ESP_ERR_NOT_SUPPORTED;
#else
    s_display = display;
    s_menu = graphics_test_create_screen(display, "Graphics test launcher");
    if (s_menu == NULL) return ESP_ERR_NO_MEM;

    const int32_t width = lv_display_get_horizontal_resolution(display);
    int32_t y = 44;
    const int32_t button_width = (width > 40) ? width - 40 : width;

#if SIBOS_CFG_GRAPHICS_TESTS_COLOR
    add_menu_button("RGB565 color bars", GRAPHICS_TEST_COLOR, y, button_width);
    y += 34;
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_GRAYSCALE
    add_menu_button("Light grayscale palette", GRAPHICS_TEST_GRAYSCALE, y, button_width);
    y += 34;
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_DARK_GRAYSCALE
    add_menu_button("Dark grayscale palette", GRAPHICS_TEST_DARK_GRAYSCALE, y, button_width);
    y += 34;
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_CURSOR
    add_menu_button("Pointer / cursor tracking", GRAPHICS_TEST_CURSOR, y, button_width);
    y += 34;
#endif
#if SIBOS_CFG_GRAPHICS_TESTS_ENABLE
    add_menu_button("Inter font comparison", GRAPHICS_TEST_FONTS, y, button_width);
    y += 34;
#endif

    lv_obj_t *hint = lv_label_create(s_menu);
    lv_label_set_text(hint, "Select a test. Use Back to return here.");
    lv_obj_set_style_text_color(
        hint, lv_color_hex(GRAPHICS_TEST_COLOR_SECONDARY), LV_PART_MAIN);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -8);

    lv_screen_load(s_menu);
    ESP_LOGI(TAG, "Graphics tests ready (%ldx%ld)",
             (long)lv_display_get_horizontal_resolution(display),
             (long)lv_display_get_vertical_resolution(display));
    return ESP_OK;
#endif
}

void graphics_tests_show_menu(void)
{
    if (s_display == NULL || s_menu == NULL) return;

    /*
     * Keep the launcher alive, but delete the previous test screen when
     * returning. Test-owned LVGL timers are released by LV_EVENT_DELETE.
     */
    lv_screen_load_anim(s_menu, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);
}

lv_display_t *graphics_tests_get_display(void)
{
    return s_display;
}
