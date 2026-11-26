#include "widgets/insert_wifi.h"

/* UI objects */
static lv_obj_t *textarea = NULL;
static lv_obj_t *password_textarea = NULL;
static lv_obj_t *keyboard = NULL;
static lv_obj_t *password_eye = NULL;

/* Password visibility state */
static bool password_visible = false;


/* Show keyboard when a textbox is clicked */
static void textarea_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if(code == LV_EVENT_CLICKED ||
       code == LV_EVENT_FOCUSED)
    {
        lv_obj_t *ta = lv_event_get_target(e);
        lv_keyboard_set_textarea(keyboard, ta);
        lv_obj_set_hidden(keyboard, false);
    }
}


/* Handle keyboard READY / CANCEL */
static void keyboard_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if(code == LV_EVENT_READY ||
       code == LV_EVENT_CANCEL)
    {
        lv_keyboard_set_textarea(keyboard, NULL);
        lv_obj_set_hidden(keyboard, true);
    }
}


/* Toggle password visibility */
static void password_eye_event_cb(lv_event_t *e)
{
    (void)e;

    password_visible = !password_visible;
    lv_textarea_set_password_mode(password_textarea, !password_visible);

    /* Update eye button symbol */
    if(password_visible) {
        lv_label_set_text(lv_obj_get_child(password_eye, 0),LV_SYMBOL_EYE_OPEN); 
        lv_textarea_set_placeholder_text(password_textarea, "Entra aqui");
    }
    else { 
        lv_label_set_text(lv_obj_get_child(password_eye, 0), LV_SYMBOL_EYE_CLOSE); 
        lv_textarea_set_placeholder_text(password_textarea, "•••••••••••");
    }
}


void simple_ui_create(lv_obj_t *parent)
{
    if(parent == NULL) parent = lv_screen_active();

    textarea = lv_textarea_create(parent);
    lv_obj_set_size(textarea, lv_pct(90), 55);
    lv_obj_align(textarea, LV_ALIGN_TOP_MID, 0, 22);
    lv_textarea_set_one_line(textarea, true);
    lv_textarea_set_placeholder_text(textarea, "Enter here");
    lv_obj_add_event_cb(textarea, textarea_event_cb, LV_EVENT_ALL, NULL);

    lv_obj_t * sid_label = lv_label_create(parent);
    lv_label_set_text(sid_label, "Wi-Fi SSID Name:");
    lv_obj_align_to(sid_label, textarea, LV_ALIGN_OUT_TOP_LEFT, 0, 3);
    lv_obj_set_style_text_font(sid_label, &lv_font_montserrat_10, LV_PART_MAIN);

    password_textarea = lv_textarea_create(parent);
    lv_obj_set_size(password_textarea, lv_pct(90), 55);
    lv_obj_align_to(password_textarea, textarea, LV_ALIGN_OUT_BOTTOM_MID, 0, 15);
    lv_textarea_set_one_line(password_textarea, true);
    lv_textarea_set_placeholder_text(password_textarea, "•••••••••••");
    lv_textarea_set_password_mode(password_textarea, true);
    lv_textarea_set_password_show_time(password_textarea, 1500);
    lv_obj_add_event_cb(password_textarea, textarea_event_cb, LV_EVENT_ALL, NULL);

    lv_obj_t * pwd_label = lv_label_create(parent);
    lv_label_set_text(pwd_label, "Wi-Fi Password:");
    lv_obj_align_to(pwd_label, password_textarea, LV_ALIGN_OUT_TOP_LEFT, 0, 3);
    lv_obj_set_style_text_font(pwd_label, &lv_font_montserrat_10, LV_PART_MAIN);

    password_eye = lv_button_create(parent);
    lv_obj_set_size(password_eye, 32, 32);
    lv_obj_set_style_pad_all(password_eye, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(password_eye, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(password_eye, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(password_eye, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_align_to(password_eye, password_textarea, LV_ALIGN_RIGHT_MID, 8, 0);
    lv_obj_add_event_cb(password_eye, password_eye_event_cb, LV_EVENT_CLICKED,NULL);

    lv_obj_t *eye_label = lv_label_create(password_eye);
    lv_label_set_text(eye_label, LV_SYMBOL_EYE_CLOSE);
    lv_obj_set_style_text_font(eye_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(eye_label, lv_color_hex(0x888888), LV_PART_MAIN);
    lv_obj_center(eye_label);

    keyboard = lv_keyboard_create(lv_display_get_layer_top(NULL));
    lv_obj_set_size(keyboard, lv_pct(100), lv_pct(50));
    lv_obj_align(keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_hidden(keyboard, true);
    lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(keyboard, true);
    lv_obj_add_event_cb(keyboard, keyboard_event_cb, LV_EVENT_ALL, NULL);
}


lv_obj_t *simple_ui_get_textarea(void){return textarea;}
lv_obj_t *simple_ui_get_password_textarea(void){return password_textarea;}