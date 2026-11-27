#include "touch_test.h"

#include <stdint.h>

#include "graphics_test_common.h"
#include "esp_log.h"

typedef struct {
    lv_display_t *display;
    lv_obj_t *screen;
    lv_obj_t *status;
    lv_obj_t *position;
    lv_obj_t *count_label;
    lv_timer_t *timer;
    bool was_pressed;
    uint32_t press_count;
    lv_point_t last_press;
} touch_test_context_t;

static const char *TAG = "touch_test";
static touch_test_context_t s_ctx;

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

static void touch_timer_cb(lv_timer_t *timer)
{
    touch_test_context_t *ctx = lv_timer_get_user_data(timer);
    if (ctx == NULL || ctx->screen == NULL) return;

    lv_indev_t *pointer = find_pointer(ctx->display);
    if (pointer == NULL) {
        lv_label_set_text(ctx->status, "No pointer/touch device registered");
        lv_label_set_text(ctx->position, "Check display backend touch configuration");
        return;
    }

    lv_point_t point = {0};
    lv_indev_get_point(pointer, &point);
    const bool pressed = (lv_indev_get_state(pointer) == LV_INDEV_STATE_PRESSED);

    if (pressed && !ctx->was_pressed) {
        ctx->press_count++;
        ctx->last_press = point;
        ESP_LOGI(TAG, "Press #%lu at (%ld, %ld)",
                 (unsigned long)ctx->press_count,
                 (long)point.x, (long)point.y);
    }
    ctx->was_pressed = pressed;

    lv_label_set_text(ctx->status, pressed ? "INPUT: PRESSED" : "INPUT: released");
    lv_label_set_text_fmt(ctx->position, "Current: (%ld, %ld) | Last press: (%ld, %ld)",
                          (long)point.x, (long)point.y,
                          (long)ctx->last_press.x, (long)ctx->last_press.y);
    lv_label_set_text_fmt(ctx->count_label, "Press count: %lu",
                          (unsigned long)ctx->press_count);
}

static void touch_screen_delete_cb(lv_event_t *event)
{
    touch_test_context_t *ctx = lv_event_get_user_data(event);
    if (ctx != NULL && ctx->timer != NULL) {
        lv_timer_delete(ctx->timer);
        ctx->timer = NULL;
    }
    if (ctx != NULL) ctx->screen = NULL;
}

esp_err_t touch_test_start(lv_display_t *display)
{
    if (display == NULL) return ESP_ERR_INVALID_ARG;
    if (s_ctx.timer != NULL) {
        lv_timer_delete(s_ctx.timer);
        s_ctx.timer = NULL;
    }

    const int32_t width = lv_display_get_horizontal_resolution(display);
    const int32_t height = lv_display_get_vertical_resolution(display);

    lv_obj_t *screen = graphics_test_create_screen(display, "Touch coordinate test");
    if (screen == NULL) return ESP_ERR_NO_MEM;

    s_ctx.display = display;
    s_ctx.screen = screen;
    s_ctx.was_pressed = false;
    s_ctx.press_count = 0;
    s_ctx.last_press.x = -1;
    s_ctx.last_press.y = -1;

    s_ctx.status = lv_label_create(screen);
    lv_label_set_text(s_ctx.status, "Waiting for a touch or pointer press...");
    lv_obj_align(s_ctx.status, LV_ALIGN_CENTER, 0, -30);

    s_ctx.position = lv_label_create(screen);
    lv_label_set_text(s_ctx.position, "Current: (-, -) | Last press: (-, -)");
    lv_obj_align(s_ctx.position, LV_ALIGN_CENTER, 0, 0);

    s_ctx.count_label = lv_label_create(screen);
    lv_label_set_text(s_ctx.count_label, "Press count: 0");
    lv_obj_align(s_ctx.count_label, LV_ALIGN_CENTER, 0, 30);

    lv_obj_t *area = lv_obj_create(screen);
    lv_obj_set_size(area, width - 20, height - 88);
    lv_obj_align(area, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(area, lv_color_hex(0x1A2B3A), 0);
    lv_obj_set_style_bg_opa(area, LV_OPA_20, 0);
    lv_obj_set_style_border_color(area, lv_color_hex(0x70A0C0), 0);
    lv_obj_set_style_border_width(area, 1, 0);
    lv_obj_set_clickable(area, true);

    /* Keep the output labels above the translucent input area. */
    lv_obj_move_foreground(s_ctx.status);
    lv_obj_move_foreground(s_ctx.position);
    lv_obj_move_foreground(s_ctx.count_label);

    graphics_test_add_back_button(screen);
    lv_obj_add_event_cb(screen, touch_screen_delete_cb, LV_EVENT_DELETE, &s_ctx);

    s_ctx.timer = lv_timer_create(touch_timer_cb, 30, &s_ctx);
    if (s_ctx.timer == NULL) return ESP_ERR_NO_MEM;

    lv_screen_load(screen);
    ESP_LOGI(TAG, "Touch screen ready (%ldx%ld); poll the pointer to track press edges",
             (long)width, (long)height);
    return ESP_OK;
}
