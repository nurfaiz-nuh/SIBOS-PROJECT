#include <LovyanGFX.hpp>
#include "lvgl_port.hpp"
#include "lgfx_config.hpp"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "lvgl_port";

LGFX lcd;

#if CONFIG_DISPLAY_PORT_COLOR_CALIBRATION_ENABLE && \
    ((CONFIG_DISPLAY_PORT_COLOR_RED_GAIN != 100) || \
     (CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN != 100) || \
     (CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN != 100))

#define DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE 1

namespace {

constexpr uint32_t COLOR_CALIBRATION_CHUNK_PIXELS = 2048;

// Keep the LVGL-owned draw buffer untouched. This scratch buffer is reused
// for bounded, synchronous LovyanGFX writes while the flush transaction is open.
alignas(4) static uint16_t s_color_calibration_chunk[COLOR_CALIBRATION_CHUNK_PIXELS];

static uint8_t s_red_lut[32];
static uint8_t s_green_lut[64];
static uint8_t s_blue_lut[32];

static void build_channel_lut(uint8_t *lut, uint8_t channel_max,
                              uint32_t gain_percent)
{
    for (uint32_t input = 0; input <= channel_max; ++input) {
        uint32_t output = (input * gain_percent + 50U) / 100U;
        if (output > channel_max) {
            output = channel_max;
        }
        lut[input] = static_cast<uint8_t>(output);
    }
}

static void initialize_color_calibration(void) // 101,100,79
{
    build_channel_lut(s_red_lut, 31U, CONFIG_DISPLAY_PORT_COLOR_RED_GAIN);
    build_channel_lut(s_green_lut, 63U, CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN);
    build_channel_lut(s_blue_lut, 31U, CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN);
}

static inline uint16_t calibrate_rgb565_swapped(uint16_t pixel_swapped)
{
    // LVGL stores RGB565_SWAPPED as the byte-swapped form of native RGB565.
    // Convert only the temporary value to native bit positions for channel
    // extraction, then restore the swapped layout expected by the existing
    // LovyanGFX writePixels(uint16_t *, len) path.
    const uint16_t native = lv_color_swap_16(pixel_swapped);

    const uint8_t red = static_cast<uint8_t>((native >> 11) & 0x1FU);
    const uint8_t green = static_cast<uint8_t>((native >> 5) & 0x3FU);
    const uint8_t blue = static_cast<uint8_t>(native & 0x1FU);

    const uint16_t corrected =
        (static_cast<uint16_t>(s_red_lut[red]) << 11) |
        (static_cast<uint16_t>(s_green_lut[green]) << 5) |
        static_cast<uint16_t>(s_blue_lut[blue]);

    return lv_color_swap_16(corrected);
}

} // namespace

#else

#define DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE 0

#endif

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

#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
    const uint16_t *source = reinterpret_cast<const uint16_t *>(px_map);
    const uint32_t pixel_count = w * h;

    // Process bounded chunks so calibration also supports legacy full-frame
    // flushes without allocating a full-screen temporary framebuffer.
    for (uint32_t offset = 0; offset < pixel_count;) {
        uint32_t chunk_count = pixel_count - offset;
        if (chunk_count > COLOR_CALIBRATION_CHUNK_PIXELS) {
            chunk_count = COLOR_CALIBRATION_CHUNK_PIXELS;
        }

        for (uint32_t i = 0; i < chunk_count; ++i) {
            s_color_calibration_chunk[i] =
                calibrate_rgb565_swapped(source[offset + i]);
        }

        lcd.writePixels(s_color_calibration_chunk, chunk_count);
        offset += chunk_count;
    }
#else
    lcd.writePixels(reinterpret_cast<uint16_t *>(px_map), w * h);
#endif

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

#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
    initialize_color_calibration();
    ESP_LOGI(TAG, "RGB565 calibration enabled (R=%d%%, G=%d%%, B=%d%%)",
             CONFIG_DISPLAY_PORT_COLOR_RED_GAIN,
             CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN,
             CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN);
#elif CONFIG_DISPLAY_PORT_COLOR_CALIBRATION_ENABLE
    ESP_LOGI(TAG, "RGB565 calibration enabled with identity gains; pixel path remains unmodified");
#endif
}

lv_indev_t *lvgl_port_register_touchpad(void)
{
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, my_touchpad_read);
    return indev;
}
