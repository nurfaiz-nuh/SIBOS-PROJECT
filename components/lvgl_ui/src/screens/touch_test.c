#include "screens/touch_test.h"
#include "widgets/top_panel.h"
#include <stdio.h>

#define TOUCH_MARKER_SIZE          6
#define TOUCH_MARKER_LIFETIME_MS   1000

static lv_obj_t *coord_label = NULL;

/* ----------------------------------------------------------
 * Touch marker timer callback
 * ---------------------------------------------------------- */
static void touch_marker_timer_cb(lv_timer_t *timer)
{
    lv_obj_t *marker = (lv_obj_t *)lv_timer_get_user_data(timer);

    if (marker != NULL) {
        lv_obj_delete(marker);
    }

    lv_timer_delete(timer);
}

/* ----------------------------------------------------------
 * Create a small touch marker
 * ---------------------------------------------------------- */
static void add_touch_marker(lv_coord_t x, lv_coord_t y)
{
    lv_obj_t *marker = lv_obj_create(lv_screen_active());

    lv_obj_set_size(marker, TOUCH_MARKER_SIZE, TOUCH_MARKER_SIZE);
    lv_obj_set_pos(marker, x - TOUCH_MARKER_SIZE / 2, y - TOUCH_MARKER_SIZE / 2);

    lv_obj_set_style_radius(marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(marker, lv_color_hex(0xFF00FF), 0);
    lv_obj_set_style_bg_opa(marker, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(marker, 0, 0);
    lv_obj_set_style_pad_all(marker, 0, 0);

    /* Don't let the marker interfere with touch input */
    lv_obj_set_ext_click_area(marker, 0);  /* Optional: no extra click area */
    lv_obj_set_clickable(marker, false);

    /* Keep the marker visible for 1 second */
    lv_timer_create(touch_marker_timer_cb, TOUCH_MARKER_LIFETIME_MS, marker);
}

/* ----------------------------------------------------------
 * Touch event callback
 * ---------------------------------------------------------- */
static void touch_test_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) {
        return;
    }

    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) {
        return;
    }

    lv_point_t point;
    lv_indev_get_point(indev, &point);

    /* Terminal feedback */
    printf(">touch_x:%d >touch_y:%d\r\n",
       (int)point.x,
       (int)point.y);

    /* Display feedback */
    if (coord_label != NULL) {
        lv_label_set_text_fmt(
            coord_label,
            "Touch: (%d, %d)",
            (int)point.x,
            (int)point.y
        );
    }

    /* Leave a marker at this position */
    add_touch_marker(point.x, point.y);
}

/* ----------------------------------------------------------
 * Create touch test UI
 * ---------------------------------------------------------- */
void touch_test_ui_create(void)
{
    lv_obj_t *screen = lv_screen_active();

    /* Background */
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x111111), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

    /* Coordinate label - Top-left, with a little padding */
    coord_label = lv_label_create(screen);
    lv_label_set_text(coord_label, "Touch: ---, ---");
    lv_obj_align(coord_label, LV_ALIGN_TOP_LEFT, 8, 8); 

    lv_obj_set_style_text_color(coord_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(coord_label, &lv_font_montserrat_14, 0);

    /* Touch events */
    lv_obj_add_event_cb(screen, touch_test_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(screen, touch_test_event_cb, LV_EVENT_PRESSING, NULL);

    top_panel_init(screen);
    lv_screen_load(screen);
}
