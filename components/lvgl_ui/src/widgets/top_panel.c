#include "widgets/top_panel.h"
#include "widgets/insert_wifi.h"

#define TOP_PANEL_HEIGHT     200     // more than 200 due to keyboard
#define PULL_UP_THRESHOLD    (-40)   // px dragged upward to trigger retract
#define DRAG_TRIGGER_ZONE_Y   40    // px from top of panel to accept drag input
#define TOP_PULL_ZONE_Y       25    // Restrict pull-down gesture to visible status bar

static lv_obj_t *ui_top_panel = NULL;
static bool s_strip_press_started = false;

/* Animation callback to set the Y position */
static void set_obj_y_anim_cb(void *obj, int32_t v)
{
    lv_obj_set_y((lv_obj_t *)obj, v);
}

/* Callback to hide the panel after sliding up */
static void top_panel_anim_completed_cb(lv_anim_t *a)
{
    lv_obj_t *panel = (lv_obj_t *)a->var;
    bool hide_on_finish = (bool)(intptr_t)a->user_data;

    if (hide_on_finish) {
        lv_obj_set_hidden(panel, true);
    }
}

/* Animate panel vertically */
static void animate_top_panel_to_y(lv_obj_t *panel_obj, int32_t target_y, bool hide_on_finish)
{
    if (panel_obj == NULL) return;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, panel_obj);
    lv_anim_set_exec_cb(&a, set_obj_y_anim_cb);
    lv_anim_set_values(&a, lv_obj_get_y(panel_obj), target_y);
    lv_anim_set_duration(&a, 300);
    lv_anim_set_completed_cb(&a, top_panel_anim_completed_cb);
    lv_anim_set_user_data(&a, (void *)(intptr_t)hide_on_finish);
    lv_anim_start(&a);
}

/* Retract and hide the top panel */
static void hide_top_panel(void)
{
    if (ui_top_panel != NULL) {
        animate_top_panel_to_y(ui_top_panel, -TOP_PANEL_HEIGHT, true);
    }
}

/* Tracks cumulative vertical drag on the panel itself */
static void panel_drag_event_cb(lv_event_t *e)
{
    lv_event_code_t code  = lv_event_get_code(e);
    lv_obj_t       *panel = lv_event_get_current_target_obj(e);

    if (code == LV_EVENT_PRESSING) {
        lv_indev_t *indev = lv_indev_active();
        if (indev == NULL) return;

        /* Get the absolute touch position */
        lv_point_t touch_pos;
        lv_indev_get_point(indev, &touch_pos);

        /* Only allow drag if touch is within the trigger zone near the top */
        if (touch_pos.y > DRAG_TRIGGER_ZONE_Y) return;

        lv_point_t vect;
        lv_indev_get_vect(indev, &vect);

        /* Only track upward movement (negative y vector) */
        if (vect.y < 0) {
            int32_t new_y = lv_obj_get_y(panel) + vect.y;

            /* Clamp so the panel cannot be dragged below its resting position */
            if (new_y > 0) new_y = 0;

            lv_obj_set_y(panel, new_y);
        }
    } else if (code == LV_EVENT_RELEASED) {
        int32_t current_y = lv_obj_get_y(panel);

        /* If dragged up past the threshold, retract the panel */
        if (current_y < PULL_UP_THRESHOLD) {
            animate_top_panel_to_y(panel, -TOP_PANEL_HEIGHT, true);
        } else {
            /* Otherwise snap back to fully open position */
            animate_top_panel_to_y(panel, 0, false);
        }
    }
}

/* Gesture callback on the panel to retract via upward swipe */
static void panel_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_GESTURE) {
        lv_indev_t *indev = lv_indev_active();
        if (indev == NULL) return;

        lv_dir_t gesture_dir = lv_indev_get_gesture_dir(indev);
        if (gesture_dir == LV_DIR_TOP) {
            hide_top_panel();
        }
    }
}

static void show_top_panel(void)
{
    if (ui_top_panel == NULL) {
        ui_top_panel = lv_obj_create(lv_display_get_layer_top(NULL));
        lv_obj_set_size(ui_top_panel, LV_PCT(100), TOP_PANEL_HEIGHT);
        lv_obj_set_y(ui_top_panel, -TOP_PANEL_HEIGHT);
        lv_obj_set_style_radius(ui_top_panel, 0, LV_PART_MAIN);

        lv_obj_set_clickable(ui_top_panel, true);
        lv_obj_set_scrollable(ui_top_panel, false);
        lv_obj_set_gesture_bubble(ui_top_panel, false);

        simple_ui_create(ui_top_panel);

        /* Drag events to follow finger movement */
        lv_obj_add_event_cb(ui_top_panel, panel_drag_event_cb, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(ui_top_panel, panel_drag_event_cb, LV_EVENT_RELEASED, NULL);

        /* Gesture event to catch quick upward flick/swipe */
        lv_obj_add_event_cb(ui_top_panel, panel_event_cb, LV_EVENT_GESTURE, NULL);
    }

    lv_obj_set_hidden(ui_top_panel, false);
    animate_top_panel_to_y(ui_top_panel, 0, false);
}

static void top_strip_gesture_event_cb(lv_event_t *e)
{
    lv_event_code_t event_code = lv_event_get_code(e);

    if (event_code == LV_EVENT_PRESSED) {
        s_strip_press_started = true;
    } else if (event_code == LV_EVENT_RELEASED || event_code == LV_EVENT_PRESS_LOST) {
        s_strip_press_started = false;
    } else if (event_code == LV_EVENT_GESTURE) {
        if (!s_strip_press_started) return;

        lv_indev_t *indev = lv_indev_active();
        if (indev == NULL) return;

        lv_dir_t gesture_dir = lv_indev_get_gesture_dir(indev);
        if (gesture_dir == LV_DIR_BOTTOM) {
            show_top_panel();
        }
        s_strip_press_started = false;
    }
}

void top_panel_init(lv_obj_t *screen_root)
{
    if (screen_root == NULL) return;

    /* Keep the screen pressed and scrolling even if the finger slides into top_strip */
    lv_obj_set_press_lock(screen_root, true);

    /* Create the narrow touch strip at the very top of the screen */
    lv_obj_t *top_strip = lv_obj_create(screen_root);
    lv_obj_set_size(top_strip, LV_PCT(100), TOP_PULL_ZONE_Y);
    lv_obj_set_pos(top_strip, 0, 0);

    /* Make it completely transparent and borderless */
    lv_obj_set_style_bg_opa(top_strip, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(top_strip, 0, LV_PART_MAIN);

    /* Configure interaction and prevent event/scroll propagation */
    lv_obj_set_clickable(top_strip, true);
    lv_obj_set_scrollable(top_strip, false);
    lv_obj_set_scroll_chain(top_strip, false);
    lv_obj_set_gesture_bubble(top_strip, false);

    /* Listen for press start, lost, release, and gesture */
    lv_obj_add_event_cb(top_strip, top_strip_gesture_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(top_strip, top_strip_gesture_event_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(top_strip, top_strip_gesture_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(top_strip, top_strip_gesture_event_cb, LV_EVENT_GESTURE, NULL);
}
