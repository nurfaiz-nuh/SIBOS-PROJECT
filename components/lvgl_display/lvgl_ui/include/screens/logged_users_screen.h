#ifndef LVGL_UI_LOGGED_USERS_SCREEN_H
#define LVGL_UI_LOGGED_USERS_SCREEN_H

#include "lvgl.h"
#include "lvgl_ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *logged_users_screen_create(lv_obj_t *parent);
void logged_users_screen_set_account_status(bool available, bool configured);
void logged_users_screen_set_users(const lvgl_master_user_entry_t *users, size_t count);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_LOGGED_USERS_SCREEN_H */
