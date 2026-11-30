#ifndef LVGL_UI_FILE_MANAGER_SCREEN_H
#define LVGL_UI_FILE_MANAGER_SCREEN_H

#include "lvgl.h"
#include "lvgl_ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *file_manager_screen_create(lv_obj_t *parent);
void file_manager_screen_set_entries(const lvgl_master_file_entry_t *entries, size_t count);
void file_manager_screen_refresh(void);
void file_manager_screen_lock_nvs(void);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_FILE_MANAGER_SCREEN_H */
