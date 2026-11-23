#include <LovyanGFX.hpp>
#include "lvgl_port.hpp"
#include "lgfx_config.hpp"

#include "esp_log.h"

static const char *TAG = "lvgl_port";

LGFX lcd;

// Flush callback: Transfer internal buffer LVGL to LovyanGFX
// Mirrors my_configs: startWrite() / setAddrWindow() / writePixels() / endWrite()
static void my_disp_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    uint_fast32_t w = (area->x2 - area->x1 + 1);
    uint_fast32_t h = (area->y2 - area->y1 + 1);

    lcd.startWrite();
    lcd.setAddrWindow(area->x1, area->y1, w, h);
    lcd.writePixels((uint16_t *)px_map, w * h);
    lcd.endWrite();

    lv_display_flush_ready(disp);
}

// Touchpad callback: Read coordinates of XPT2046 from LovyanGFX
static void my_touchpad_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    uint_fast16_t touchX, touchY;
    bool touched = lcd.getTouch(&touchX, &touchY);

    if (!touched) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    // Pass coordinates straight through to LVGL.
    // LGFX's getTouch() already applies TOUCH_ROT internally (via
    // convertRawXY), so coordinates arrive aligned with the panel's
    // display orientation. LVGL then applies its own display rotation
    // (lv_display_set_rotation) in indev_pointer_proc.
    data->state = LV_INDEV_STATE_PRESSED;
    data->point.x = touchX;
    data->point.y = touchY;
    ESP_LOGD(TAG, "Touch: (%u, %u)", touchX, touchY);
}

void lvgl_port_register_disp_flush(lv_display_t *disp)
{
    lv_display_set_flush_cb(disp, my_disp_flush);
}

void lcd_init(void)
{
    lcd.init();
}

lv_indev_t *lvgl_port_register_touchpad(void)
{
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, my_touchpad_read);
    return indev;
}
