#include <LovyanGFX.hpp>
#include "lvgl_port.hpp"
#include "lgfx_config.hpp"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "lvgl_port";

LGFX lcd;

// FPS cap for legacy mode (~13 FPS = ~77ms per frame)
#if CONFIG_DISPLAY_PORT_LEGACY_FPS_CAP
static uint32_t s_last_flush_time = 0;
static const uint32_t LEGACY_MIN_FLUSH_INTERVAL_MS = 77;  // ~13 FPS
#endif

// Flush callback: Transfer internal buffer LVGL to LovyanGFX
// Mirrors my_configs: startWrite() / setAddrWindow() / writePixels() / endWrite()
static void my_disp_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    uint_fast32_t w = (area->x2 - area->x1 + 1);
    uint_fast32_t h = (area->y2 - area->y1 + 1);

    lcd.startWrite();
    lcd.setAddrWindow(area->x1, area->y1, w, h);
    lcd.writePixels((uint16_t *)px_map, w * h);
    // lcd.setSwapBytes(true);
    lcd.endWrite();

#if CONFIG_DISPLAY_PORT_LEGACY_FPS_CAP
    // Cap framerate to ~13 FPS to mimic old test-lvgl baseline
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    uint32_t elapsed = now - s_last_flush_time;
    if (elapsed < LEGACY_MIN_FLUSH_INTERVAL_MS) {
        vTaskDelay(pdMS_TO_TICKS(LEGACY_MIN_FLUSH_INTERVAL_MS - elapsed));
    }
    s_last_flush_time = xTaskGetTickCount() * portTICK_PERIOD_MS;
#endif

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
