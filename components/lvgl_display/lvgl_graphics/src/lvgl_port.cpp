#include <LovyanGFX.hpp>
#include "lvgl_port.hpp"
#include "lgfx_config.hpp"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "lvgl_port";

LGFX lcd;

static lvgl_port_perf_stats_t s_perf_stats;

void lvgl_port_perf_reset(void)
{
    s_perf_stats = {};
}

void lvgl_port_perf_get_stats(lvgl_port_perf_stats_t *stats)
{
    if (stats != nullptr) {
        *stats = s_perf_stats;
    }
}

#if CONFIG_DISPLAY_PORT_COLOR_CALIBRATION_ENABLE && \
    ((CONFIG_DISPLAY_PORT_COLOR_RED_GAIN != 100) || \
     (CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN != 100) || \
     (CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN != 100))
#define DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE 1
#else
#define DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE 0
#endif

namespace {

constexpr uint32_t COLOR_CALIBRATION_CHUNK_PIXELS = 2048;

#if CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH

// LVGL's RGB888 pixels are stored B,G,R. Repack them explicitly into the
// ILI9341's RGB666 wire order: R,G,B, with the unused low two bits cleared.
// This deliberately bypasses LovyanGFX's automatic RGB888 source conversion
// so the controller receives an unambiguous three-byte pixel stream.
alignas(4) static uint8_t s_rgb666_chunk[COLOR_CALIBRATION_CHUNK_PIXELS * 3];

#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
static uint8_t s_red_lut[256];
static uint8_t s_green_lut[256];
static uint8_t s_blue_lut[256];

static void build_channel_lut(uint8_t *lut, uint32_t channel_max,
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

static void initialize_color_calibration(void)
{
    build_channel_lut(s_red_lut, 255U, CONFIG_DISPLAY_PORT_COLOR_RED_GAIN);
    build_channel_lut(s_green_lut, 255U, CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN);
    build_channel_lut(s_blue_lut, 255U, CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN);
}
#endif

static inline void convert_rgb888_bgr_to_ili9341_rgb666(const uint8_t *source,
                                                        uint8_t *dest)
{
#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
    const uint8_t red = s_red_lut[source[2]];
    const uint8_t green = s_green_lut[source[1]];
    const uint8_t blue = s_blue_lut[source[0]];
#else
    const uint8_t red = source[2];
    const uint8_t green = source[1];
    const uint8_t blue = source[0];
#endif

    // ILI9341 COLMOD 0x66 uses the upper six bits of each RGB byte.
    dest[0] = red & 0xFCU;
    dest[1] = green & 0xFCU;
    dest[2] = blue & 0xFCU;
}

#else

#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
// Keep the LVGL-owned RGB565_SWAPPED draw buffer untouched. This temporary
// chunk preserves the original byte-swapped format expected by LovyanGFX.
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

static void initialize_color_calibration(void)
{
    build_channel_lut(s_red_lut, 31U, CONFIG_DISPLAY_PORT_COLOR_RED_GAIN);
    build_channel_lut(s_green_lut, 63U, CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN);
    build_channel_lut(s_blue_lut, 31U, CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN);
}

static inline uint16_t calibrate_rgb565_swapped(uint16_t pixel_swapped)
{
    // LVGL stores RGB565_SWAPPED as the byte-swapped form of native RGB565.
    // Convert only the temporary value to native bit positions for channel
    // extraction, then restore the swapped layout expected by LovyanGFX.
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
#endif // DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE

#endif // CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH

} // namespace

// FPS cap for legacy mode (~13 FPS = ~77ms per frame)
#if CONFIG_DISPLAY_PORT_LEGACY_FPS_CAP
static uint32_t s_last_flush_time = 0;
static const uint32_t LEGACY_MIN_FLUSH_INTERVAL_MS = 77;  // ~13 FPS
#endif

// Flush callback: transfer the LVGL draw buffer through LovyanGFX.
static void my_disp_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    const uint32_t w = static_cast<uint32_t>(area->x2 - area->x1 + 1);
    const uint32_t h = static_cast<uint32_t>(area->y2 - area->y1 + 1);
    const uint32_t pixel_count = w * h;
    const int64_t flush_started_us = esp_timer_get_time();
    int64_t convert_elapsed_us = 0;
    int64_t write_elapsed_us = 0;

    lcd.startWrite();
    lcd.setAddrWindow(area->x1, area->y1, w, h);
    const int64_t setup_elapsed_us =
        esp_timer_get_time() - flush_started_us;

#if CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH

    const uint8_t *source = px_map;

    // Convert in bounded chunks so full-frame flushes never need a second
    // full-screen framebuffer. The temporary bytes already match the panel
    // transfer format, so swap=false requests a direct three-byte copy.
    for (uint32_t offset = 0; offset < pixel_count;) {
        uint32_t chunk_count = pixel_count - offset;
        if (chunk_count > COLOR_CALIBRATION_CHUNK_PIXELS) {
            chunk_count = COLOR_CALIBRATION_CHUNK_PIXELS;
        }

        const int64_t convert_started_us = esp_timer_get_time();
        for (uint32_t i = 0; i < chunk_count; ++i) {
            convert_rgb888_bgr_to_ili9341_rgb666(
                source + ((offset + i) * 3U),
                s_rgb666_chunk + (i * 3U));
        }
        convert_elapsed_us += esp_timer_get_time() - convert_started_us;

        // s_rgb666_chunk is R,G,B in memory and matches LovyanGFX's
        // rgb888_3Byte destination representation. No channel conversion
        // is requested here; the bytes go to the ILI9341 in RGB666 mode.
        const int64_t write_started_us = esp_timer_get_time();
        lcd.writePixels(static_cast<const void *>(s_rgb666_chunk),
                        chunk_count, false);
        write_elapsed_us += esp_timer_get_time() - write_started_us;
        offset += chunk_count;
    }

#else

#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
    const uint16_t *source = reinterpret_cast<const uint16_t *>(px_map);

    // Process bounded chunks so calibration supports both partial and
    // legacy full-frame flushes without another full-screen allocation.
    for (uint32_t offset = 0; offset < pixel_count;) {
        uint32_t chunk_count = pixel_count - offset;
        if (chunk_count > COLOR_CALIBRATION_CHUNK_PIXELS) {
            chunk_count = COLOR_CALIBRATION_CHUNK_PIXELS;
        }

        const int64_t convert_started_us = esp_timer_get_time();
        for (uint32_t i = 0; i < chunk_count; ++i) {
            s_color_calibration_chunk[i] =
                calibrate_rgb565_swapped(source[offset + i]);
        }
        convert_elapsed_us += esp_timer_get_time() - convert_started_us;

        const int64_t write_started_us = esp_timer_get_time();
        lcd.writePixels(s_color_calibration_chunk, chunk_count);
        write_elapsed_us += esp_timer_get_time() - write_started_us;
        offset += chunk_count;
    }
#else
    const int64_t write_started_us = esp_timer_get_time();
    lcd.writePixels(reinterpret_cast<uint16_t *>(px_map), pixel_count);
    write_elapsed_us += esp_timer_get_time() - write_started_us;
#endif

#endif // CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH

    const int64_t end_write_started_us = esp_timer_get_time();
    lcd.endWrite();
    const int64_t end_write_elapsed_us =
        esp_timer_get_time() - end_write_started_us;
    const int64_t flush_elapsed_us =
        esp_timer_get_time() - flush_started_us;

    s_perf_stats.flush_count++;
    s_perf_stats.flush_pixels += pixel_count;
    s_perf_stats.flush_total_us += (uint64_t)flush_elapsed_us;
    s_perf_stats.convert_total_us += (uint64_t)convert_elapsed_us;
    s_perf_stats.write_total_us += (uint64_t)write_elapsed_us;
    s_perf_stats.end_write_total_us += (uint64_t)end_write_elapsed_us;
    if ((uint64_t)flush_elapsed_us > s_perf_stats.flush_max_us) {
        s_perf_stats.flush_max_us = (uint64_t)flush_elapsed_us;
    }

    if (flush_elapsed_us >= 20000) {
        ESP_LOGW(TAG,
                 "Slow LCD flush: %lld ms area=(%d,%d %ux%u) pixels=%lu "
                 "setup=%lld us convert=%lld us write=%lld us end=%lld us",
                 (long long)(flush_elapsed_us / 1000LL),
                 (int)area->x1, (int)area->y1,
                 (unsigned)w, (unsigned)h,
                 (unsigned long)pixel_count,
                 (long long)setup_elapsed_us,
                 (long long)convert_elapsed_us,
                 (long long)write_elapsed_us,
                 (long long)end_write_elapsed_us);
    }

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
    const int64_t touch_started_us = esp_timer_get_time();
    bool touched = lcd.getTouch(&touchX, &touchY);
    const int64_t touch_elapsed_us =
        esp_timer_get_time() - touch_started_us;

    s_perf_stats.touch_read_count++;
    s_perf_stats.touch_total_us += (uint64_t)touch_elapsed_us;
    if ((uint64_t)touch_elapsed_us > s_perf_stats.touch_max_us) {
        s_perf_stats.touch_max_us = (uint64_t)touch_elapsed_us;
    }

    if (touch_elapsed_us >= 20000) {
        ESP_LOGW(TAG, "Slow XPT2046 touch read: %lld us",
                 (long long)touch_elapsed_us);
    }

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

#if CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    // ILI9341 18-bit mode uses three RGB bytes per pixel (COLMOD 0x66).
    // LovyanGFX uses its 24-bit / three-byte output representation for this
    // controller mode; the flush callback supplies RGB666-aligned channel
    // bytes directly.
    lcd.setColorDepth(24);
#else
    lcd.setColorDepth(16);
#endif

#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
    initialize_color_calibration();
#if CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    ESP_LOGI(TAG, "RGB888 -> ILI9341 RGB666 calibration enabled (R=%d%%, G=%d%%, B=%d%%)",
             CONFIG_DISPLAY_PORT_COLOR_RED_GAIN,
             CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN,
             CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN);
#else
    ESP_LOGI(TAG, "RGB565 calibration enabled (R=%d%%, G=%d%%, B=%d%%)",
             CONFIG_DISPLAY_PORT_COLOR_RED_GAIN,
             CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN,
             CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN);
#endif
#elif CONFIG_DISPLAY_PORT_COLOR_CALIBRATION_ENABLE
    ESP_LOGI(TAG, "Color calibration enabled with identity gains; pixel path remains unmodified");
#endif

#if CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    ESP_LOGI(TAG, "ILI9341 pixel output: RGB666 (3 bytes/pixel), direct RGB byte order");
#endif
}

lv_indev_t *lvgl_port_register_touchpad(void)
{
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, my_touchpad_read);
    return indev;
}
