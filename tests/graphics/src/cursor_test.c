#include "cursor_test.h"

#include <stdint.h>

#include "graphics_test_common.h"
#include "esp_log.h"

typedef struct {
    lv_display_t *display;
    lv_obj_t *screen;
    lv_obj_t *vertical;
    lv_obj_t *horizontal;
    lv_obj_t *dot;
    lv_obj_t *readout;
    lv_timer_t *timer;
} cursor_test_context_t;

static const char *TAG = "cursor_test";
static cursor_test_context_t s_ctx;

static lv_indev_t *find_pointer(lv_display_t *display)
{
    lv_indev_t *indev = lv_indev_get_next(NULL);
    while (indev != NULL) {
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER &&
            lv_indev_get_display(indev) == display) {
            return indev;
        }
        indev = lv_indev_get_next(indev);
    }
    return NULL;
}

static void cursor_timer_cb(lv_timer_t *timer)
{
    cursor_test_context_t *ctx = lv_timer_get_user_data(timer);
    if (ctx == NULL || ctx->screen == NULL) return;

    lv_indev_t *pointer = find_pointer(ctx->display);
    if (pointer == NULL) {
        lv_label_set_text(ctx->readout, "No pointer device registered for this display");
        lv_obj_set_hidden(ctx->dot, true);
        lv_obj_set_hidden(ctx->vertical, true);
        lv_obj_set_hidden(ctx->horizontal, true);
        return;
    }

    lv_point_t point = {0};
    lv_indev_get_point(pointer, &point);
    const bool pressed = (lv_indev_get_state(pointer) == LV_INDEV_STATE_PRESSED);

    const int32_t width = lv_display_get_horizontal_resolution(ctx->display);
    const int32_t height = lv_display_get_vertical_resolution(ctx->display);
    const int32_t x = (point.x < 0) ? 0 : (point.x >= width ? width - 1 : point.x);
    const int32_t y = (point.y < 0) ? 0 : (point.y >= height ? height - 1 : point.y);

    lv_obj_set_hidden(ctx->dot, false);
    lv_obj_set_hidden(ctx->vertical, false);
    lv_obj_set_hidden(ctx->horizontal, false);

    lv_obj_set_pos(ctx->vertical, x - 1, y - 12);
    lv_obj_set_pos(ctx->horizontal, x - 12, y - 1);
    lv_obj_set_pos(ctx->dot, x - 4, y - 4);
    lv_obj_set_style_bg_color(ctx->dot,
                              pressed ? lv_color_hex(0xFF5050) : lv_color_hex(0x50E0A0),
                              0);
    lv_label_set_text_fmt(ctx->readout, "Pointer: x=%ld y=%ld | %s",
                          (long)x, (long)y, pressed ? "PRESSED" : "released");
}

static void cursor_screen_delete_cb(lv_event_t *event)
{
    cursor_test_context_t *ctx = lv_event_get_user_data(event);
    if (ctx != NULL && ctx->timer != NULL) {
        lv_timer_delete(ctx->timer);
        ctx->timer = NULL;
    }
    if (ctx != NULL) {
        ctx->screen = NULL;
    }
}

esp_err_t cursor_test_start(lv_display_t *display)
{
    if (display == NULL) return ESP_ERR_INVALID_ARG;
    if (s_ctx.timer != NULL) {
        lv_timer_delete(s_ctx.timer);
        s_ctx.timer = NULL;
    }

    const int32_t width = lv_display_get_horizontal_resolution(display);
    const int32_t height = lv_display_get_vertical_resolution(display);

    lv_obj_t *screen = graphics_test_create_screen(display, "Pointer / cursor test");
    if (screen == NULL) return ESP_ERR_NO_MEM;

    s_ctx.display = display;
    s_ctx.screen = screen;

    s_ctx.readout = lv_label_create(screen);
    lv_label_set_text(s_ctx.readout, "Waiting for pointer input...");
    lv_obj_align(s_ctx.readout, LV_ALIGN_TOP_MID, 0, 30);

    s_ctx.vertical = lv_obj_create(screen);
    lv_obj_set_size(s_ctx.vertical, 2, 24);
    lv_obj_set_style_border_width(s_ctx.vertical, 0, 0);
    lv_obj_set_style_radius(s_ctx.vertical, 0, 0);
    lv_obj_set_style_bg_color(s_ctx.vertical, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(s_ctx.vertical, LV_OPA_COVER, 0);

    s_ctx.horizontal = lv_obj_create(screen);
    lv_obj_set_size(s_ctx.horizontal, 24, 2);
    lv_obj_set_style_border_width(s_ctx.horizontal, 0, 0);
    lv_obj_set_style_radius(s_ctx.horizontal, 0, 0);
    lv_obj_set_style_bg_color(s_ctx.horizontal, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(s_ctx.horizontal, LV_OPA_COVER, 0);

    s_ctx.dot = lv_obj_create(screen);
    lv_obj_set_size(s_ctx.dot, 8, 8);
    lv_obj_set_style_radius(s_ctx.dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_ctx.dot, 1, 0);
    lv_obj_set_style_border_color(s_ctx.dot, lv_color_hex(0x101820), 0);
    lv_obj_set_style_bg_color(s_ctx.dot, lv_color_hex(0x50E0A0), 0);
    lv_obj_set_style_bg_opa(s_ctx.dot, LV_OPA_COVER, 0);

    graphics_test_add_back_button(screen);
    lv_obj_add_event_cb(screen, cursor_screen_delete_cb, LV_EVENT_DELETE, &s_ctx);

    s_ctx.timer = lv_timer_create(cursor_timer_cb, 30, &s_ctx);
    if (s_ctx.timer == NULL) return ESP_ERR_NO_MEM;

    lv_screen_load(screen);
    ESP_LOGI(TAG, "Cursor tracking screen ready (%ldx%ld)", (long)width, (long)height);
    return ESP_OK;
}
