#ifndef LVGL_UI_FIRMWARE_SCREEN_H
#define LVGL_UI_FIRMWARE_SCREEN_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *firmware_screen_create(lv_obj_t *parent);
void firmware_screen_set_active(bool active);
/* True while a firmware upload/validation/restart is blocking user input. */
bool firmware_screen_is_touch_locked(void);

/* Call from the LVGL owner task when OTA flash progress is available. */
void firmware_screen_set_flash_progress(unsigned percent);

/* Show the OTA activity spinner while verification or flashing is busy. */
void firmware_screen_set_flash_busy(bool busy);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_FIRMWARE_SCREEN_H */
