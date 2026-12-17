#include "widgets/insert_wifi.h"
#include "widgets/ui_fonts.h"
#include "widgets/ui_language.h"
#include "widgets/ui_components.h"
#include "widgets/ui_theme.h"

#include <stdbool.h>
#include <string.h>

/* UI objects */
static lv_obj_t *ssid_textarea;
static lv_obj_t *password_textarea;
static lv_obj_t *keyboard;
static lv_obj_t *password_eye;
static lv_obj_t *connection_spinner;
static lv_obj_t *connection_status_label;

static simple_ui_connect_cb_t s_connect_cb;

/*
 * Keep LVGL's standard text-keyboard layout, but make the five punctuation
 * keys ordinary buttons. LVGL's default map marks "_", "-", ".", "," and
 * ":" as CHECKED, which applies a separate theme color to them.
 */
#define WIFI_KEYBOARD_BUTTON(width) (LV_BUTTONMATRIX_CTRL_POPOVER | (width))

static const char * const s_wifi_keyboard_map_lower[] = {
    "1#", "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", LV_SYMBOL_BACKSPACE, "\n",
    "ABC", "a", "s", "d", "f", "g", "h", "j", "k", "l", LV_SYMBOL_NEW_LINE, "\n",
    "_", "-", "z", "x", "c", "v", "b", "n", "m", ".", ",", ":", "\n",
    LV_SYMBOL_CLOSE, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};

static const lv_buttonmatrix_ctrl_t s_wifi_keyboard_ctrl_lower[] = {
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 5,
    WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4),
    WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4),
    WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4),
    WIFI_KEYBOARD_BUTTON(4), LV_BUTTONMATRIX_CTRL_CHECKED | 7,

    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 6,
    WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3),
    WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3),
    WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3),
    LV_BUTTONMATRIX_CTRL_CHECKED | 7,

    WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1),
    WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1),
    WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1),
    WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1),
    WIFI_KEYBOARD_BUTTON(1),

    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 2, 6,
    LV_BUTTONMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2
};

static const char * const s_wifi_keyboard_map_upper[] = {
    "1#", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", LV_SYMBOL_BACKSPACE, "\n",
    "abc", "A", "S", "D", "F", "G", "H", "J", "K", "L", LV_SYMBOL_NEW_LINE, "\n",
    "_", "-", "Z", "X", "C", "V", "B", "N", "M", ".", ",", ":", "\n",
    LV_SYMBOL_CLOSE, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};

static const lv_buttonmatrix_ctrl_t s_wifi_keyboard_ctrl_upper[] = {
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 5,
    WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4),
    WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4),
    WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4), WIFI_KEYBOARD_BUTTON(4),
    WIFI_KEYBOARD_BUTTON(4), LV_BUTTONMATRIX_CTRL_CHECKED | 7,

    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 6,
    WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3),
    WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3),
    WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3), WIFI_KEYBOARD_BUTTON(3),
    LV_BUTTONMATRIX_CTRL_CHECKED | 7,

    WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1),
    WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1),
    WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1),
    WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1), WIFI_KEYBOARD_BUTTON(1),
    WIFI_KEYBOARD_BUTTON(1),

    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 2, 6,
    LV_BUTTONMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 2
};

/*
 * Button-matrix indices count every mapped key, including LV_SYMBOL_NEW_LINE;
 * only the literal "\\n" map entries separate rows. Keep these IDs in sync
 * with the four-row Wi-Fi maps above.
 */
#define WIFI_KEYBOARD_CLOSE_BUTTON_ID 35U
#define WIFI_KEYBOARD_OK_BUTTON_ID    39U

static void wifi_keyboard_draw_task_added_cb(lv_event_t *event)
{
    lv_draw_task_t *draw_task = lv_event_get_draw_task(event);
    if (draw_task == NULL) {
        return;
    }

    /*
     * Button-matrix key backgrounds are emitted as fill tasks and their
     * captions as label tasks. Apply the same semantic color to the fill,
     * while keeping the glyph dark enough to remain readable on it.
     */
    lv_draw_fill_dsc_t *fill_dsc = lv_draw_task_get_fill_dsc(draw_task);
    if (fill_dsc != NULL && fill_dsc->base.part == LV_PART_ITEMS) {
        switch (fill_dsc->base.id1) {
        case WIFI_KEYBOARD_CLOSE_BUTTON_ID:
            fill_dsc->color = lv_color_hex(UI_COLOR_RED);
            fill_dsc->opa = LV_OPA_COVER;
            break;

        case WIFI_KEYBOARD_OK_BUTTON_ID:
            fill_dsc->color = lv_color_hex(UI_COLOR_GREEN);
            fill_dsc->opa = LV_OPA_COVER;
            break;

        default:
            break;
        }
    }

    lv_draw_label_dsc_t *label_dsc = lv_draw_task_get_label_dsc(draw_task);
    if (label_dsc == NULL || label_dsc->base.part != LV_PART_ITEMS) {
        return;
    }

    switch (label_dsc->base.id1) {
    case WIFI_KEYBOARD_CLOSE_BUTTON_ID:
    case WIFI_KEYBOARD_OK_BUTTON_ID:
        label_dsc->color = lv_color_hex(UI_COLOR_BACKGROUND);
        break;

    default:
        break;
    }
}

#undef WIFI_KEYBOARD_BUTTON

/*
 * Trailing icon placement, measured from the OUTER right edge of each
 * text area. Increase an inset to move that icon left; decrease it to
 * move the icon right. The two controls are intentionally independent.
 */
#define WIFI_PASSWORD_EYE_RIGHT_INSET          (-57)
#define WIFI_CONNECTION_SPINNER_RIGHT_INSET    (-32)
#define WIFI_CONNECTION_SPINNER_VERTICAL_OFFSET (-9)
#define WIFI_PASSWORD_EYE_SIZE                 32
#define WIFI_CONNECTION_SPINNER_SIZE           18

/*
 * Match the NVS PIN dialog architecture: the trailing control is a sibling
 * overlay, aligned directly to the textarea rather than being placed inside
 * its content area. The Wi-Fi page and its fields use percentage dimensions,
 * so their final geometry can change after this page is first constructed.
 * The size-change callbacks below keep these sibling overlays attached to
 * their fields whenever LVGL resolves or updates those dimensions.
 */
static void align_wifi_trailing_icon(lv_obj_t *icon,
                                     lv_obj_t *textarea,
                                     lv_coord_t right_inset,
                                     lv_coord_t vertical_offset)
{
    if (icon == NULL || textarea == NULL ||
        lv_obj_get_parent(icon) != lv_obj_get_parent(textarea)) {
        return;
    }

    /*
     * lv_obj_align_to() updates the screen layout before calculating the
     * relative position. When called from LV_EVENT_SIZE_CHANGED, LVGL is
     * already inside that layout pass and the textarea's new coordinates
     * have already been stored.
     */
    lv_obj_align_to(icon, textarea, LV_ALIGN_RIGHT_MID,
                    -right_inset, vertical_offset);
}

static void password_textarea_size_changed_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_SIZE_CHANGED) {
        return;
    }

    align_wifi_trailing_icon(password_eye,
                             lv_event_get_target_obj(event),
                             WIFI_PASSWORD_EYE_RIGHT_INSET, 0);
}

static void ssid_textarea_size_changed_cb(lv_event_t *event)
{
    if (lv_event_get_code(event) != LV_EVENT_SIZE_CHANGED) {
        return;
    }

    align_wifi_trailing_icon(connection_spinner,
                             lv_event_get_target_obj(event),
                             WIFI_CONNECTION_SPINNER_RIGHT_INSET,
                             WIFI_CONNECTION_SPINNER_VERTICAL_OFFSET);
}

/* Password visibility state */
static bool password_visible;

static void style_wifi_textarea(lv_obj_t *textarea)
{
    if (textarea == NULL) {
        return;
    }

    lv_obj_set_style_bg_color(textarea,
                              ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(textarea, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_text_color(textarea,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_set_style_border_color(textarea,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_border_color(textarea,
                                  ui_theme_get_color(UI_THEME_COLOR_ACCENT),
                                  LV_PART_MAIN | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(textarea, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(textarea, 6, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(textarea, 0, LV_PART_MAIN);
}

/* Show the on-screen keyboard for the text area that was selected. */
static void textarea_event_cb(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_CLICKED || code == LV_EVENT_FOCUSED) {
        lv_obj_t *textarea = lv_event_get_target_obj(event);
        lv_keyboard_set_textarea(keyboard, textarea);
        lv_obj_set_hidden(keyboard, false);
        lv_obj_move_foreground(keyboard);
    }
}

/* Keyboard OK advances from SSID to password, then submits the credentials. */
static void keyboard_event_cb(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);

    if (code == LV_EVENT_CANCEL) {
        lv_keyboard_set_textarea(keyboard, NULL);
        lv_obj_set_hidden(keyboard, true);
        return;
    }

    if (code != LV_EVENT_READY) {
        return;
    }

    lv_obj_t *active_textarea = lv_keyboard_get_textarea(keyboard);

    if (active_textarea == ssid_textarea) {
        lv_keyboard_set_textarea(keyboard, password_textarea);
        lv_textarea_set_cursor_pos(password_textarea, LV_TEXTAREA_CURSOR_LAST);
        lv_obj_set_hidden(keyboard, false);
        return;
    }

    if (active_textarea != password_textarea) {
        lv_keyboard_set_textarea(keyboard, NULL);
        lv_obj_set_hidden(keyboard, true);
        return;
    }

    const char *ssid = lv_textarea_get_text(ssid_textarea);
    const char *password = lv_textarea_get_text(password_textarea);

    lv_keyboard_set_textarea(keyboard, NULL);
    lv_obj_set_hidden(keyboard, true);

    if (ssid == NULL || ssid[0] == '\0') {
        simple_ui_set_wifi_status("Please enter a network name (SSID).",
                                  SIMPLE_UI_WIFI_ERROR);
        return;
    }

    if (s_connect_cb != NULL) {
        simple_ui_set_wifi_status("Submitting Wi-Fi credentials...",
                                  SIMPLE_UI_WIFI_BUSY);
        s_connect_cb(ssid, password != NULL ? password : "");
    } else {
        simple_ui_set_wifi_status("Wi-Fi connection is unavailable.",
                                  SIMPLE_UI_WIFI_ERROR);
    }
}

/* Toggle password visibility without changing the entered value. */
static void password_eye_event_cb(lv_event_t *event)
{
    (void)event;

    password_visible = !password_visible;
    lv_textarea_set_password_mode(password_textarea, !password_visible);
    lv_textarea_set_placeholder_text(password_textarea, ui_language_translate_text("Enter Password"));

    lv_label_set_text(lv_obj_get_child(password_eye, 0),
                      password_visible ? LV_SYMBOL_EYE_OPEN : LV_SYMBOL_EYE_CLOSE);
}

void simple_ui_create(lv_obj_t *parent, simple_ui_connect_cb_t connect_cb)
{
    if (parent == NULL) {
        parent = lv_screen_active();
    }
    if (parent == NULL) {
        return;
    }

    s_connect_cb = connect_cb;
    /* Keep the password visible while entering it; the eye button can
     * switch back to masked mode whenever desired. */
    password_visible = true;

    lv_obj_t *title = lv_label_create(parent);
    lv_label_set_text(title, ui_language_translate_text("WI-FI STA CONFIG"));
    lv_obj_set_width(title, lv_pct(100));
    lv_obj_set_style_text_font(title, UI_FONT_SEMIBOLD(12), LV_PART_MAIN);
    lv_obj_set_style_text_color(title, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 5);

    lv_obj_t *ssid_label = lv_label_create(parent);
    lv_label_set_text(ssid_label, ui_language_translate_text("Name"));
    lv_obj_set_width(ssid_label, lv_pct(88));
    lv_obj_set_style_text_font(ssid_label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(ssid_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(ssid_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(ssid_label, LV_ALIGN_TOP_MID, 0, 20);

    ssid_textarea = lv_textarea_create(parent);
    style_wifi_textarea(ssid_textarea);
    lv_obj_set_size(ssid_textarea, lv_pct(88), 35);
    lv_obj_set_style_pad_right(ssid_textarea, 40, LV_PART_MAIN);
    lv_obj_align(ssid_textarea, LV_ALIGN_TOP_MID, 0, 33);
    lv_textarea_set_one_line(ssid_textarea, true);
    lv_textarea_set_max_length(ssid_textarea, 32);
    lv_textarea_set_placeholder_text(ssid_textarea, ui_language_translate_text("Enter Wi-Fi SSID"));
    lv_obj_add_event_cb(ssid_textarea, textarea_event_cb, LV_EVENT_ALL, NULL);

    lv_obj_t *password_label = lv_label_create(parent);
    lv_label_set_text(password_label, ui_language_translate_text("Password"));
    lv_obj_set_width(password_label, lv_pct(88));
    lv_obj_set_style_text_font(password_label, UI_FONT_REGULAR(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(password_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(password_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(password_label, LV_ALIGN_TOP_MID, 0, 69);

    password_textarea = lv_textarea_create(parent);
    style_wifi_textarea(password_textarea);
    lv_obj_set_size(password_textarea, lv_pct(88), 35);
    lv_obj_set_style_pad_right(password_textarea, 40, LV_PART_MAIN);
    lv_obj_align(password_textarea, LV_ALIGN_TOP_MID, 0, 82);
    lv_textarea_set_one_line(password_textarea, true);
    lv_textarea_set_max_length(password_textarea, 64);
    lv_textarea_set_placeholder_text(password_textarea, ui_language_translate_text("Enter Password"));
    lv_textarea_set_password_mode(password_textarea, !password_visible);
    lv_textarea_set_password_show_time(password_textarea, 1500);
    lv_obj_add_event_cb(password_textarea, textarea_event_cb, LV_EVENT_ALL, NULL);

    password_eye = ui_button_create_cancelable(parent);
    lv_obj_set_size(password_eye, WIFI_PASSWORD_EYE_SIZE, WIFI_PASSWORD_EYE_SIZE);
    lv_obj_set_style_pad_all(password_eye, 0, LV_PART_MAIN);
    lv_obj_set_style_border_width(password_eye, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(password_eye, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(password_eye, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_add_event_cb(password_textarea,
                        password_textarea_size_changed_cb,
                        LV_EVENT_SIZE_CHANGED, NULL);
    align_wifi_trailing_icon(password_eye, password_textarea,
                             WIFI_PASSWORD_EYE_RIGHT_INSET, 0);
    lv_obj_move_foreground(password_eye);
    lv_obj_add_event_cb(password_eye, password_eye_event_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *eye_label = lv_label_create(password_eye);
    lv_label_set_text(eye_label,
                      password_visible ? LV_SYMBOL_EYE_OPEN : LV_SYMBOL_EYE_CLOSE);
    lv_obj_set_style_text_font(eye_label, UI_FONT_REGULAR(16), LV_PART_MAIN);
    lv_obj_set_style_text_color(eye_label, ui_theme_get_color(UI_THEME_COLOR_TEXT), LV_PART_MAIN);
    lv_obj_center(eye_label);

    connection_spinner = lv_spinner_create(parent);
    lv_obj_set_size(connection_spinner,
                    WIFI_CONNECTION_SPINNER_SIZE,
                    WIFI_CONNECTION_SPINNER_SIZE);
    lv_spinner_set_anim_duration(connection_spinner, 1000);
    lv_spinner_set_arc_sweep(connection_spinner, 180);
    lv_obj_set_style_arc_width(connection_spinner, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(connection_spinner, ui_theme_get_color(UI_THEME_COLOR_BORDER), LV_PART_MAIN);
    lv_obj_set_style_arc_width(connection_spinner, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(connection_spinner, ui_theme_get_color(UI_THEME_COLOR_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(connection_spinner, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(connection_spinner, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_border_opa(connection_spinner, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_clickable(connection_spinner, false);
    lv_obj_add_event_cb(ssid_textarea,
                        ssid_textarea_size_changed_cb,
                        LV_EVENT_SIZE_CHANGED, NULL);
    align_wifi_trailing_icon(connection_spinner, ssid_textarea,
                             WIFI_CONNECTION_SPINNER_RIGHT_INSET,
                             WIFI_CONNECTION_SPINNER_VERTICAL_OFFSET);
    lv_obj_move_foreground(connection_spinner);
    lv_obj_set_hidden(connection_spinner, true);

    connection_status_label = lv_label_create(parent);
    lv_obj_set_width(connection_status_label, lv_pct(90));
    lv_label_set_long_mode(connection_status_label, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(connection_status_label, "Enter Wi-Fi credentials to connect.");
    lv_obj_set_style_text_font(connection_status_label, UI_FONT_SEMIBOLD(10), LV_PART_MAIN);
    lv_obj_set_style_text_color(connection_status_label, ui_theme_get_color(UI_THEME_COLOR_MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_align(connection_status_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(connection_status_label, LV_ALIGN_TOP_MID, 0, 126);

    keyboard = lv_keyboard_create(lv_display_get_layer_top(NULL));
    /* Use the freed status-bar space to give the keyboard more room while
     * keeping the complete password field visible just above it. */
    lv_obj_set_size(keyboard, lv_pct(100), lv_pct(50));
    lv_obj_align(keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_hidden(keyboard, true);
    lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);
    /* Retain the default layout/colors; only remove CHECKED from punctuation. */
    lv_keyboard_set_map(keyboard, LV_KEYBOARD_MODE_TEXT_LOWER,
                        s_wifi_keyboard_map_lower, s_wifi_keyboard_ctrl_lower);
    lv_keyboard_set_map(keyboard, LV_KEYBOARD_MODE_TEXT_UPPER,
                        s_wifi_keyboard_map_upper, s_wifi_keyboard_ctrl_upper);
    lv_keyboard_set_popovers(keyboard, true);
    lv_obj_set_style_bg_color(keyboard,
                              ui_theme_get_color(UI_THEME_COLOR_PANEL),
                              LV_PART_MAIN);
    lv_obj_set_style_text_color(keyboard,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_MAIN);
    lv_obj_set_style_border_color(keyboard,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_MAIN);
    lv_obj_set_style_bg_color(keyboard,
                              ui_theme_get_color(UI_THEME_COLOR_CARD),
                              LV_PART_ITEMS);
    lv_obj_set_style_text_color(keyboard,
                                ui_theme_get_color(UI_THEME_COLOR_TEXT),
                                LV_PART_ITEMS);
    lv_obj_set_style_border_color(keyboard,
                                  ui_theme_get_color(UI_THEME_COLOR_BORDER),
                                  LV_PART_ITEMS);

    /* Recolor only the CLOSE and OK key glyphs; preserve every key background. */
    lv_obj_add_event_cb(keyboard, wifi_keyboard_draw_task_added_cb,
                        LV_EVENT_DRAW_TASK_ADDED, NULL);
    lv_obj_set_send_draw_task_events(keyboard, true);

    simple_ui_refresh_keyboard_theme();

    lv_obj_add_event_cb(keyboard, keyboard_event_cb, LV_EVENT_ALL, NULL);
}

/*
 * Keep the keyboard key palette from the light-first firmware appearance in
 * both themes. Only the keyboard's outer background follows theme changes.
 */
void simple_ui_refresh_keyboard_theme(void)
{
    style_wifi_textarea(ssid_textarea);
    style_wifi_textarea(password_textarea);

    if (keyboard == NULL) {
        return;
    }

    lv_obj_set_style_bg_color(keyboard,
                              ui_theme_get_color(UI_THEME_COLOR_PANEL),
                              LV_PART_MAIN);

    /* Preserve the key colors that looked best with the light-first
     * firmware palette. Only the keyboard's outer panel changes with theme. */
    lv_obj_set_style_bg_color(keyboard,
                              lv_color_hex(UI_COLOR_CARD),
                              LV_PART_ITEMS);
    lv_obj_set_style_text_color(keyboard,
                                lv_color_hex(UI_COLOR_TEXT),
                                LV_PART_ITEMS);
    lv_obj_set_style_border_color(keyboard,
                                  lv_color_hex(UI_COLOR_BORDER),
                                  LV_PART_ITEMS);
}

void simple_ui_set_wifi_status(const char *message, simple_ui_wifi_status_t status)
{
    if (connection_status_label == NULL || connection_spinner == NULL) {
        return;
    }

    const char *text = (message != NULL) ? message : "";
    if (strcmp(lv_label_get_text(connection_status_label), text) != 0) {
        lv_label_set_text(connection_status_label, text);
    }

    lv_color_t color = ui_theme_get_color(UI_THEME_COLOR_MUTED);
    switch (status) {
    case SIMPLE_UI_WIFI_BUSY:
        color = ui_theme_get_color(UI_THEME_COLOR_ACCENT);
        break;
    case SIMPLE_UI_WIFI_CONNECTED:
        color = ui_theme_get_color(UI_THEME_COLOR_BRIGHT_GREEN);
        break;
    case SIMPLE_UI_WIFI_ERROR:
        color = lv_color_hex(0xFF0000);
        break;
    case SIMPLE_UI_WIFI_IDLE:
    default:
        color = ui_theme_get_color(UI_THEME_COLOR_MUTED);
        break;
    }

    lv_obj_set_style_text_color(connection_status_label, color, LV_PART_MAIN);

    /* lv_spinner owns its 1000 ms / 180-degree animation. Only its
     * visibility follows the Wi-Fi manager state. */
    const bool busy = (status == SIMPLE_UI_WIFI_BUSY);
    lv_obj_set_hidden(connection_spinner, !busy);
}

void simple_ui_hide_keyboard(void)
{
    if (keyboard == NULL) return;
    lv_keyboard_set_textarea(keyboard, NULL);
    lv_obj_set_hidden(keyboard, true);
}

lv_obj_t *simple_ui_get_textarea(void)
{
    return ssid_textarea;
}

lv_obj_t *simple_ui_get_password_textarea(void)
{
    return password_textarea;
}
