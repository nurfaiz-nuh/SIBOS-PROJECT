#ifndef KEYBOARD_UI_H
#define KEYBOARD_UI_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SIMPLE_UI_WIFI_IDLE = 0,
    SIMPLE_UI_WIFI_BUSY,
    SIMPLE_UI_WIFI_CONNECTED,
    SIMPLE_UI_WIFI_ERROR,
} simple_ui_wifi_status_t;

typedef void (*simple_ui_connect_cb_t)(const char *ssid, const char *password);

/**
 * Create the top-panel STA credentials form and its initially hidden keyboard.
 */
void simple_ui_create(lv_obj_t *parent, simple_ui_connect_cb_t connect_cb);

/** Update the connection message, spinner and status color from the Wi-Fi state. */
void simple_ui_set_wifi_status(const char *message, simple_ui_wifi_status_t status);

/** Hide the Wi-Fi keyboard when leaving the Wi-Fi settings page/panel. */
void simple_ui_hide_keyboard(void);

/** Reapply the keyboard key palette after an application theme change. */
void simple_ui_refresh_keyboard_theme(void);

/** Get the SSID and password text areas. */
lv_obj_t *simple_ui_get_textarea(void);
lv_obj_t *simple_ui_get_password_textarea(void);

#ifdef __cplusplus
}
#endif

#endif /* KEYBOARD_UI_H */
