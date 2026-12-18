#include "project_config.h"
#include "qemu_disp_driver.hpp"

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lcd_qemu_rgb.h"
#include "esp_lcd_panel_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "qemu_disp";

static esp_lcd_panel_handle_t s_qemu_panel;
static void *s_qemu_framebuffer;
static size_t s_qemu_framebuffer_size;
static uint16_t s_qemu_width;
static uint16_t s_qemu_height;
static bool s_display_power_save;

#if SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
static constexpr esp_lcd_rgb_qemu_bpp_t QEMU_PANEL_BPP = RGB_QEMU_BPP_32;
static constexpr lv_color_format_t QEMU_COLOR_FORMAT = LV_COLOR_FORMAT_ARGB8888;
static constexpr const char *QEMU_COLOR_FORMAT_NAME = "ARGB8888";
#else
static constexpr esp_lcd_rgb_qemu_bpp_t QEMU_PANEL_BPP = RGB_QEMU_BPP_16;
static constexpr lv_color_format_t QEMU_COLOR_FORMAT = LV_COLOR_FORMAT_RGB565;
static constexpr const char *QEMU_COLOR_FORMAT_NAME = "RGB565";
#endif

static esp_err_t qemu_panel_prepare(uint16_t h_res, uint16_t v_res)
{
    if (h_res == 0U || v_res == 0U) {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_qemu_panel != NULL) {
        return (s_qemu_width == h_res && s_qemu_height == v_res)
                   ? ESP_OK
                   : ESP_ERR_INVALID_STATE;
    }

    const esp_lcd_rgb_qemu_config_t panel_config = {
        .width = h_res,
        .height = v_res,
        .bpp = QEMU_PANEL_BPP,
    };

    esp_lcd_panel_handle_t panel = NULL;
    esp_err_t error = esp_lcd_new_rgb_qemu(&panel_config, &panel);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not create QEMU RGB panel: %s",
                 esp_err_to_name(error));
        return error;
    }

    error = esp_lcd_panel_reset(panel);
    if (error == ESP_OK) {
        error = esp_lcd_panel_init(panel);
    }
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "QEMU panel reset/initialization failed: %s",
                 esp_err_to_name(error));
        (void)esp_lcd_panel_del(panel);
        return error;
    }

    void *framebuffer = NULL;
    error = esp_lcd_rgb_qemu_get_frame_buffer(panel, &framebuffer);
    if (error != ESP_OK || framebuffer == NULL) {
        ESP_LOGE(TAG, "Could not access QEMU host framebuffer: %s",
                 esp_err_to_name(error));
        (void)esp_lcd_panel_del(panel);
        return error != ESP_OK ? error : ESP_ERR_INVALID_STATE;
    }

    s_qemu_panel = panel;
    s_qemu_framebuffer = framebuffer;
    s_qemu_width = h_res;
    s_qemu_height = v_res;
    s_qemu_framebuffer_size =
        static_cast<size_t>(h_res) * static_cast<size_t>(v_res) *
        static_cast<size_t>(QEMU_PANEL_BPP) / 8U;
    s_display_power_save = false;

    ESP_LOGI(TAG, "QEMU framebuffer ready before LVGL (%ux%u, %s)",
             h_res, v_res, QEMU_COLOR_FORMAT_NAME);
    return ESP_OK;
}


// Keep the QEMU partial buffers at the same 40-row height as before.
static constexpr uint32_t QEMU_BUFFER_LINES = 40;

/* A compact 5x7 font keeps the pre-LVGL splash self-contained. */
struct qemu_splash_glyph_t {
    char character;
    uint8_t rows[7];
};

static const qemu_splash_glyph_t QEMU_SPLASH_FONT[] = {
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
    {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'J', {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
    {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}},
    {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}},
    {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}},
    {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x10, 0x1E, 0x01, 0x01, 0x1E}},
    {'6', {0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}},
    {':', {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00}},
};

static void qemu_splash_pixel(int32_t x, int32_t y,
                              uint8_t red, uint8_t green, uint8_t blue)
{
    if (s_qemu_framebuffer == NULL || x < 0 || y < 0 ||
        x >= s_qemu_width || y >= s_qemu_height) {
        return;
    }

    const size_t index = static_cast<size_t>(y) * s_qemu_width +
                         static_cast<size_t>(x);
#if SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    static_cast<uint32_t *>(s_qemu_framebuffer)[index] =
        0xFF000000U | (static_cast<uint32_t>(red) << 16) |
        (static_cast<uint32_t>(green) << 8) | blue;
#else
    const uint16_t color =
        static_cast<uint16_t>(((red & 0xF8U) << 8) |
                              ((green & 0xFCU) << 3) |
                              (blue >> 3));
    static_cast<uint16_t *>(s_qemu_framebuffer)[index] = color;
#endif
}

static void qemu_splash_fill_rect(int32_t x, int32_t y,
                                  int32_t width, int32_t height,
                                  uint32_t color)
{
    const uint8_t red = static_cast<uint8_t>((color >> 16) & 0xFFU);
    const uint8_t green = static_cast<uint8_t>((color >> 8) & 0xFFU);
    const uint8_t blue = static_cast<uint8_t>(color & 0xFFU);
    for (int32_t row = y; row < y + height; ++row) {
        for (int32_t column = x; column < x + width; ++column) {
            qemu_splash_pixel(column, row, red, green, blue);
        }
    }
}

static void qemu_splash_rect(int32_t x, int32_t y,
                             int32_t width, int32_t height,
                             int32_t thickness, uint32_t color)
{
    qemu_splash_fill_rect(x, y, width, thickness, color);
    qemu_splash_fill_rect(x, y + height - thickness,
                          width, thickness, color);
    qemu_splash_fill_rect(x, y, thickness, height, color);
    qemu_splash_fill_rect(x + width - thickness, y,
                          thickness, height, color);
}

static const uint8_t *qemu_splash_glyph(char character)
{
    if (character == ' ') {
        static const uint8_t blank[7] = {};
        return blank;
    }
    for (const auto &glyph : QEMU_SPLASH_FONT) {
        if (glyph.character == character) {
            return glyph.rows;
        }
    }
    static const uint8_t unknown[7] = {
        0x1F, 0x11, 0x15, 0x15, 0x15, 0x11, 0x1F
    };
    return unknown;
}

static void qemu_splash_text(const char *text, int32_t center_x,
                             int32_t top_y, uint8_t scale, uint32_t color)
{
    if (text == NULL || scale == 0U) {
        return;
    }

    const size_t length = strlen(text);
    const int32_t text_width =
        length == 0U ? 0 : static_cast<int32_t>(length * 6U * scale - scale);
    int32_t cursor_x = center_x - text_width / 2;
    const uint8_t red = static_cast<uint8_t>((color >> 16) & 0xFFU);
    const uint8_t green = static_cast<uint8_t>((color >> 8) & 0xFFU);
    const uint8_t blue = static_cast<uint8_t>(color & 0xFFU);

    for (size_t index = 0; index < length; ++index) {
        const uint8_t *rows = qemu_splash_glyph(text[index]);
        for (int32_t row = 0; row < 7; ++row) {
            for (int32_t column = 0; column < 5; ++column) {
                if ((rows[row] & (1U << (4 - column))) == 0U) {
                    continue;
                }
                for (uint8_t sy = 0; sy < scale; ++sy) {
                    for (uint8_t sx = 0; sx < scale; ++sx) {
                        qemu_splash_pixel(cursor_x + column * scale + sx,
                                          top_y + row * scale + sy,
                                          red, green, blue);
                    }
                }
            }
        }
        cursor_x += 6 * scale;
    }
}

static void qemu_splash_draw(uint16_t width, uint16_t height,
                             const char *firmware_version)
{
    const uint32_t background = 0x121F2EU;
    const uint32_t border = 0x2F4357U;
    const uint32_t logo_fill = 0x1B3145U;
    const uint32_t accent = 0x53BEDEU;
    const uint32_t foreground = 0xF1F6FAU;
    const uint32_t secondary = 0x9DB3C5U;
    const uint32_t track = 0x304558U;
    const int32_t center_x = width / 2;
    const int32_t content_shift_y = height / 30;  // 8 px on the 320x240 panel.
    const int32_t logo_center_y = height * 23 / 100 - content_shift_y;
    const int32_t logo_size = 42;
    const int32_t logo_left = center_x - logo_size / 2;
    const int32_t logo_top = logo_center_y - logo_size / 2;

    char version_line[48];
    if (firmware_version != NULL && firmware_version[0] != '\0') {
        snprintf(version_line, sizeof(version_line), "FIRMWARE %s",
                 firmware_version);
    } else {
        snprintf(version_line, sizeof(version_line), "FIRMWARE BUILD");
    }
    version_line[sizeof(version_line) - 1U] = '\0';

    memset(s_qemu_framebuffer, 0, s_qemu_framebuffer_size);
    qemu_splash_fill_rect(0, 0, width, height, background);
    qemu_splash_rect(8, 8, width - 16, height - 16, 1, border);

    qemu_splash_fill_rect(logo_left, logo_top, logo_size, logo_size, logo_fill);
    qemu_splash_rect(logo_left, logo_top, logo_size, logo_size, 2, accent);
    qemu_splash_text("S", center_x, logo_center_y - 14, 4, accent);

    qemu_splash_text("SIBOS", center_x,
                     height * 42 / 100 - content_shift_y, 3, foreground);
    qemu_splash_text("ESP32-S3 CONTROL SYSTEM",
                     center_x, height * 57 / 100 - content_shift_y,
                     1, secondary);
    qemu_splash_fill_rect(width / 4, height * 68 / 100 - content_shift_y,
                          width / 2, 1, border);
    qemu_splash_text("INITIALIZING SYSTEM",
                     center_x, height * 76 / 100 - content_shift_y,
                     1, foreground);

    const int32_t progress_width = width / 2;
    const int32_t progress_x = center_x - progress_width / 2;
    const int32_t progress_y = height * 86 / 100 - content_shift_y;
    qemu_splash_fill_rect(progress_x, progress_y,
                          progress_width, 4, track);
    qemu_splash_fill_rect(progress_x, progress_y,
                          progress_width / 3, 4, accent);

    qemu_splash_text(version_line, center_x,
                     height * 92 / 100 - 3 - content_shift_y,
                     1, secondary);
}

// FPS cap for legacy mode (~13 FPS = ~77ms per frame)
#if CONFIG_DISPLAY_PORT_LEGACY_FPS_CAP
static uint32_t s_last_flush_time = 0;
static const uint32_t LEGACY_MIN_FLUSH_INTERVAL_MS = 77;  // ~13 FPS
#endif

static void qemu_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    if (s_display_power_save) {
        /* Do not allow clock/status redraws to illuminate the sleeping window. */
        lv_display_flush_ready(disp);
        return;
    }

    esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)lv_display_get_driver_data(disp);

    /* The esp_lcd panel API uses exclusive end coordinates. */
    esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, px_map);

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

// Prepare the virtual QEMU panel in the same pre-LVGL startup stage as
// the physical LovyanGFX backend. The host framebuffer is already accessible
// before an LVGL display object or draw buffers exist.
void lcd_init(void)
{
    const esp_err_t error = qemu_panel_prepare(
        CONFIG_DISPLAY_PORT_H_RES, CONFIG_DISPLAY_PORT_V_RES);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "QEMU pre-LVGL panel initialization failed: %s",
                 esp_err_to_name(error));
    }
}

extern "C" void lvgl_port_show_boot_splash(const char *firmware_version)
{
    if (s_qemu_panel == NULL || s_qemu_framebuffer == NULL) {
        lcd_init();
    }
    if (s_qemu_panel == NULL || s_qemu_framebuffer == NULL) {
        ESP_LOGW(TAG, "Skipping QEMU boot splash: framebuffer is unavailable");
        return;
    }

    qemu_splash_draw(s_qemu_width, s_qemu_height, firmware_version);
    const esp_err_t error = esp_lcd_rgb_qemu_refresh(s_qemu_panel);
    if (error != ESP_OK) {
        ESP_LOGW(TAG, "QEMU boot splash refresh failed: %s",
                 esp_err_to_name(error));
    } else {
        ESP_LOGI(TAG, "Native QEMU framebuffer boot splash rendered");
    }
}

esp_err_t qemu_disp_driver_set_power_save(bool enabled)
{
    if (s_qemu_panel == NULL || s_qemu_framebuffer == NULL ||
        s_qemu_framebuffer_size == 0U) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_display_power_save == enabled) {
        return ESP_OK;
    }

    if (enabled) {
        /* QEMU's panel driver does not implement disp_on_off. Clear only its
         * shared host framebuffer, retaining LVGL's own draw buffers intact. */
        s_display_power_save = true;
        memset(s_qemu_framebuffer, 0, s_qemu_framebuffer_size);
        const esp_err_t error = esp_lcd_rgb_qemu_refresh(s_qemu_panel);
        if (error != ESP_OK) {
            s_display_power_save = false;
            return error;
        }
        ESP_LOGI(TAG, "QEMU display window blanked for inactivity");
    } else {
        s_display_power_save = false;
        ESP_LOGI(TAG, "QEMU display window resumed");
    }
    return ESP_OK;
}

lv_display_t *qemu_disp_driver_init(uint16_t h_res, uint16_t v_res)
{
    ESP_LOGI(TAG, "Initializing QEMU Virtual RGB Panel (%dx%d, %s)...",
             h_res, v_res, QEMU_COLOR_FORMAT_NAME);

    /* Reuse the panel/framebuffer created before lv_init(). */
    esp_err_t err = qemu_panel_prepare(h_res, v_res);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "QEMU framebuffer preparation failed: %s",
                 esp_err_to_name(err));
        return NULL;
    }
    esp_lcd_panel_handle_t panel_handle = s_qemu_panel;

    // Create LVGL display
    lv_display_t *disp = lv_display_create(h_res, v_res);
    if (disp == NULL) {
        ESP_LOGE(TAG, "Failed to create LVGL display");
        return NULL;
    }

    lv_display_set_driver_data(disp, panel_handle);
    lv_display_set_flush_cb(disp, qemu_flush_cb);
    lv_display_set_color_format(disp, QEMU_COLOR_FORMAT);

    // Allocate two 40-row draw buffers using the selected color format.
    const uint32_t stride = lv_draw_buf_width_to_stride(h_res, QEMU_COLOR_FORMAT);
    const uint32_t buffer_size = stride * QEMU_BUFFER_LINES;
    void *buf1 = heap_caps_malloc(buffer_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    void *buf2 = heap_caps_malloc(buffer_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);

    if (buf1 == NULL || buf2 == NULL) {
        ESP_LOGE(TAG, "Failed to allocate %s draw buffers (%u bytes each)",
                 QEMU_COLOR_FORMAT_NAME, (unsigned)buffer_size);
        if (buf1) heap_caps_free(buf1);
        if (buf2) heap_caps_free(buf2);
        lv_display_delete(disp);
        return NULL;
    }

    lv_display_set_buffers(disp, buf1, buf2, buffer_size, LV_DISPLAY_RENDER_MODE_PARTIAL);

    ESP_LOGI(TAG, "QEMU display initialized: %s, stride=%u, buffer=%u bytes x2",
             QEMU_COLOR_FORMAT_NAME, (unsigned)stride, (unsigned)buffer_size);
    return disp;
}
