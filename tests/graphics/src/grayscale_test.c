#include "grayscale_test.h"

#include <stdio.h>
#include <stdint.h>

#include "esp_log.h"
#include "graphics_test_common.h"
#include "display_port.h"

static const char *TAG = "grayscale_test";

typedef struct {
    uint8_t level;
    const char *description;
} grayscale_sample_t;

/* Neutral RGB888 samples, deliberately denser near white for gamma inspection. */
static const grayscale_sample_t s_palette[] = {
    {0x20, "dark grey"}, {0x40, "dark grey"},
    {0x60, "grey"}, {0x80, "mid grey"},
    {0xA0, "light grey"}, {0xB0, "light grey"},
    {0xC0, "light grey"}, {0xD0, "near white"},
    {0xD5, "near white"}, {0xE0, "near white"},
    {0xE8, "near white"}, {0xF0, "near white"},
    {0xF4, "near white"}, {0xF8, "near white"},
    {0xFC, "near white"}, {0xFF, "white"},
};

/* Run after LVGL flushes the palette so the read samples panel GRAM. */
static void grayscale_miso_readback_cb(lv_timer_t *timer)
{
    lv_display_t *display = (lv_display_t *)lv_timer_get_user_data(timer);
    if (display == NULL) { lv_timer_delete(timer); return; }
    const int32_t width = lv_display_get_horizontal_resolution(display);
    const int32_t height = lv_display_get_vertical_resolution(display);
    const int32_t columns = 2;
    const int32_t rows = (int32_t)(sizeof(s_palette) / sizeof(s_palette[0])) / columns;
    const int32_t top = 39, bottom = 39;
    const int32_t cell_width = width / columns;
    const int32_t cell_height = (height - top - bottom) / rows;
    ESP_LOGI(TAG, "MISO readback: one RGB pixel per light-grey patch after display flush");
    for (size_t i = 0; i < sizeof(s_palette) / sizeof(s_palette[0]); ++i) {
        const int32_t col = (int32_t)(i % (size_t)columns);
        const int32_t row = (int32_t)(i / (size_t)columns);
        const uint16_t x = (uint16_t)(col * cell_width + 4);
        const uint16_t y = (uint16_t)(top + row * cell_height + 4);
        const uint8_t expected = s_palette[i].level;
        uint8_t red = 0, green = 0, blue = 0;
        const esp_err_t error = display_port_read_pixel_rgb(x, y, &red, &green, &blue);
        if (error == ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGI(TAG, "MISO readback unavailable: QEMU uses a virtual RGB framebuffer (no SPI/MISO bus)");
            break;
        }
        if (error != ESP_OK) {
            ESP_LOGW(TAG, "MISO[%02u/%02u] @(%u,%u): read failed: %s",
                     (unsigned)(i + 1U), (unsigned)(sizeof(s_palette) / sizeof(s_palette[0])),
                     (unsigned)x, (unsigned)y, esp_err_to_name(error));
            continue;
        }
        ESP_LOGI(TAG, "MISO[%02u/%02u] @(%u,%u): expected=#%02X%02X%02X read=#%02X%02X%02X delta=(%+d,%+d,%+d)",
                 (unsigned)(i + 1U), (unsigned)(sizeof(s_palette) / sizeof(s_palette[0])),
                 (unsigned)x, (unsigned)y, (unsigned)expected, (unsigned)expected, (unsigned)expected,
                 (unsigned)red, (unsigned)green, (unsigned)blue,
                 (int)red - (int)expected, (int)green - (int)expected, (int)blue - (int)expected);
    }
    lv_timer_delete(timer);
}

esp_err_t grayscale_test_start(lv_display_t *display)
{
    if (display == NULL) return ESP_ERR_INVALID_ARG;

    const int32_t width = lv_display_get_horizontal_resolution(display);
    const int32_t height = lv_display_get_vertical_resolution(display);
    const int32_t columns = 2;
    const int32_t rows = (int32_t)(sizeof(s_palette) / sizeof(s_palette[0])) / columns;
    const int32_t top = 39;
    const int32_t bottom = 39;
    const int32_t usable_height = height - top - bottom;
    const int32_t cell_width = width / columns;
    const int32_t cell_height = usable_height / rows;

    if (width < 160 || height < 140 || cell_height < 12) {
        ESP_LOGE(TAG, "Display too small for grayscale palette: %ldx%ld",
                 (long)width, (long)height);
        return ESP_ERR_NOT_SUPPORTED;
    }

    lv_obj_t *screen = graphics_test_create_screen(display, "Light grayscale / gamma test");
    if (screen == NULL) return ESP_ERR_NO_MEM;

    lv_obj_t *subtitle = lv_label_create(screen);
    lv_label_set_text(subtitle, "Neutral RGB | compare near-white steps");
    lv_obj_align(subtitle, LV_ALIGN_TOP_MID, 0, 23);

    ESP_LOGI(TAG, "Palette start: %u neutral samples, RGB888 input, display=%ldx%ld",
             (unsigned)(sizeof(s_palette) / sizeof(s_palette[0])),
             (long)width, (long)height);

    for (size_t i = 0; i < sizeof(s_palette) / sizeof(s_palette[0]); ++i) {
        const int32_t col = (int32_t)(i % (size_t)columns);
        const int32_t row = (int32_t)(i / (size_t)columns);
        const int32_t x = col * cell_width;
        const int32_t y = top + row * cell_height;
        const int32_t w = (col == columns - 1) ? width - x : cell_width;
        const int32_t h = (row == rows - 1) ? height - bottom - y : cell_height;
        const uint8_t level = s_palette[i].level;
        const uint32_t rgb = ((uint32_t)level << 16) |
                             ((uint32_t)level << 8) | (uint32_t)level;

        lv_obj_t *patch = lv_obj_create(screen);
        if (patch == NULL) return ESP_ERR_NO_MEM;
        lv_obj_set_size(patch, w, h);
        lv_obj_set_pos(patch, x, y);
        lv_obj_set_style_radius(patch, 0, 0);
        lv_obj_set_style_border_width(patch, 1, 0);
        lv_obj_set_style_border_color(
            patch, lv_color_hex(level >= 0xD0 ? 0xB0B0B0 : 0x606060), 0);
        lv_obj_set_style_pad_all(patch, 0, 0);
        lv_obj_set_style_bg_color(patch, lv_color_hex(rgb), 0);
        lv_obj_set_style_bg_opa(patch, LV_OPA_COVER, 0);

        char label_text[16];
        (void)snprintf(label_text, sizeof(label_text), "#%06lX",
                       (unsigned long)rgb);
        lv_obj_t *label = lv_label_create(patch);
        lv_label_set_text(label, label_text);
        lv_obj_set_style_text_color(
            label, level >= 0x80 ? lv_color_hex(0x101010)
                                 : lv_color_hex(0xFFFFFF), 0);
        lv_obj_center(label);

        ESP_LOGI(TAG,
                 "Palette[%02u/%02u] RGB=#%06lX (R=%u G=%u B=%u), %s, rect=(%ld,%ld %ldx%ld)",
                 (unsigned)(i + 1U),
                 (unsigned)(sizeof(s_palette) / sizeof(s_palette[0])),
                 (unsigned long)rgb,
                 (unsigned)level, (unsigned)level, (unsigned)level,
                 s_palette[i].description,
                 (long)x, (long)y, (long)w, (long)h);
    }

    graphics_test_add_back_button(screen);
    lv_screen_load(screen);
    if (lv_timer_create(grayscale_miso_readback_cb, 500, display) == NULL) {
        ESP_LOGE(TAG, "Could not schedule MISO readback timer");
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "Palette displayed; physical ILI9341 MISO readback scheduled (QEMU reports unsupported)");
    return ESP_OK;
}
