#include "lvgl_buffer.h"

#include <stddef.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "lvgl_buffer";

static uint32_t buffer_memory_caps(display_port_buffer_memory_t memory)
{
    if (memory == DISPLAY_PORT_BUFFER_MEMORY_PSRAM) {
        return MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA;
    }

    return MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
}

static lv_display_render_mode_t to_lvgl_render_mode(display_port_render_mode_t mode)
{
    return (mode == DISPLAY_PORT_RENDER_MODE_FULL)
               ? LV_DISPLAY_RENDER_MODE_FULL
               : LV_DISPLAY_RENDER_MODE_PARTIAL;
}

lvgl_buffer_set_t *lvgl_buffer_set_create(const lvgl_buffer_config_t *config)
{
    if (config == NULL) {
        ESP_LOGE(TAG, "Buffer configuration is NULL");
        return NULL;
    }

    if (config->count < 1 || config->count > 3) {
        ESP_LOGE(TAG, "Unsupported buffer count: %u", config->count);
        return NULL;
    }

    uint32_t height = config->v_res;

    if (config->render_mode == DISPLAY_PORT_RENDER_MODE_PARTIAL) {
        height = config->lines;

        if (height == 0) {
            ESP_LOGE(TAG, "Partial render mode requires buffer lines");
            return NULL;
        }

        if (height > config->v_res) {
            height = config->v_res;
        }
    }

    const uint32_t stride = lv_draw_buf_width_to_stride(config->h_res, config->color_format);
    const uint32_t size = stride * height;
    const uint32_t caps = buffer_memory_caps(config->memory);

    lvgl_buffer_set_t *set = heap_caps_calloc(1, sizeof(lvgl_buffer_set_t), MALLOC_CAP_INTERNAL);
    if (set == NULL) {
        ESP_LOGE(TAG, "Failed to allocate buffer set");
        return NULL;
    }

    set->size = size;
    set->stride = stride;
    set->height = height;
    set->count = config->count;
    set->color_format = config->color_format;
    set->render_mode = to_lvgl_render_mode(config->render_mode);

    for (uint8_t i = 0; i < config->count; i++) {
        set->buf[i] = heap_caps_malloc(size, caps);
        if (set->buf[i] == NULL) {
            ESP_LOGE(TAG, "Failed to allocate draw buffer %u (%u bytes)", i, (unsigned)size);
            lvgl_buffer_set_free(set);
            return NULL;
        }
    }

    if (config->count == 3) {
        for (uint8_t i = 0; i < 3; i++) {
            lv_result_t result = lv_draw_buf_init(&set->draw_buf[i], config->h_res, height,
                                                 config->color_format, stride,
                                                 set->buf[i], size);
            if (result != LV_RESULT_OK) {
                ESP_LOGE(TAG, "Failed to initialize draw buffer %u", i);
                lvgl_buffer_set_free(set);
                return NULL;
            }
        }
    }

    ESP_LOGI(TAG, "Allocated %u buffer(s): %ux%u, %u bytes each, %s",
             config->count, config->h_res, (unsigned)height, (unsigned)size,
             config->memory == DISPLAY_PORT_BUFFER_MEMORY_PSRAM ? "PSRAM" : "internal RAM");

    return set;
}

void lvgl_buffer_set_apply(lv_display_t *disp, lvgl_buffer_set_t *set)
{
    if (disp == NULL || set == NULL) {
        ESP_LOGE(TAG, "Invalid display or buffer set");
        return;
    }

    switch (set->count) {
    case 1:
        lv_display_set_buffers(disp, set->buf[0], NULL, set->size, set->render_mode);
        break;

    case 2:
        lv_display_set_buffers(disp, set->buf[0], set->buf[1], set->size, set->render_mode);
        break;

    case 3:
        lv_display_set_draw_buffers(disp, &set->draw_buf[0], &set->draw_buf[1]);
        lv_display_set_3rd_draw_buffer(disp, &set->draw_buf[2]);
        lv_display_set_render_mode(disp, set->render_mode);
        break;

    default:
        ESP_LOGE(TAG, "Unsupported buffer count: %u", set->count);
        break;
    }
}

void lvgl_buffer_set_free(lvgl_buffer_set_t *set)
{
    if (set == NULL) {
        return;
    }

    for (uint8_t i = 0; i < 3; i++) {
        if (set->buf[i] != NULL) {
            heap_caps_free(set->buf[i]);
            set->buf[i] = NULL;
        }
    }

    heap_caps_free(set);
}
