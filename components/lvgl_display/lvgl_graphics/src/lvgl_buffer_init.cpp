
#include "lvgl_buffer_init.hpp"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "sdkconfig.h"
#include <stdint.h>
#include <stddef.h>

#if SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
// The physical ILI9341 receives RGB666-compatible 3-byte pixels from this
// RGB888 LVGL draw buffer. QEMU uses its own ARGB8888 display path.
#define DISPLAY_PORT_DRAW_COLOR_FORMAT LV_COLOR_FORMAT_RGB888
#else
#define DISPLAY_PORT_DRAW_COLOR_FORMAT LV_COLOR_FORMAT_RGB565_SWAPPED
#endif

static const char *TAG = "LVGL_BUFFER_INIT";

// ============================================================
// LEGACY BUFFERING (single buffer, no DMA, full frame)
// Used by *_first presets for "before optimization" baseline
// ============================================================

#if CONFIG_DISPLAY_PORT_BUFFERING_LEGACY
    static lv_display_t *create_legacy_display(
        uint16_t h_res, uint16_t v_res,
        lv_display_render_mode_t mode
    ) {
        ESP_LOGI(TAG, "Initializing LEGACY buffering: single buffer, full frame, no DMA");

        uint32_t stride = lv_draw_buf_width_to_stride(h_res, DISPLAY_PORT_DRAW_COLOR_FORMAT);
        size_t buffer_size = stride * v_res;  // Always full frame

        // Single buffer, no DMA caps
        void *buf1 = heap_caps_malloc(buffer_size, MALLOC_CAP_INTERNAL);
        if (buf1 == nullptr) {
            ESP_LOGE(TAG, "Legacy buffer allocation failed");
            return nullptr;
        }

        lv_display_t *disp = lv_display_create(h_res, v_res);
        if (disp == nullptr) {
            ESP_LOGE(TAG, "Display creation failed");
            heap_caps_free(buf1);
            return nullptr;
        }

        lv_display_set_color_format(disp, DISPLAY_PORT_DRAW_COLOR_FORMAT);
        lv_display_set_buffers(disp, buf1, NULL, (uint32_t)buffer_size, LV_DISPLAY_RENDER_MODE_FULL);

        ESP_LOGI(TAG, "Legacy buffering ready: %ux%u, %u bytes, single buffer, no DMA",
                h_res, v_res, (unsigned)buffer_size);

        return disp;
    }
#endif

// ============================================================
// BUFFER DESCRIPTORS FOR TRIPLE BUFFERING
// ============================================================

// Each display configuration has its own descriptors.
// This avoids descriptor sharing between different displays.

static lv_draw_buf_t triple_internal_partial_1;
static lv_draw_buf_t triple_internal_partial_2;
static lv_draw_buf_t triple_internal_partial_3;

static lv_draw_buf_t triple_internal_full_1;
static lv_draw_buf_t triple_internal_full_2;
static lv_draw_buf_t triple_internal_full_3;

static lv_draw_buf_t triple_psram_partial_1;
static lv_draw_buf_t triple_psram_partial_2;
static lv_draw_buf_t triple_psram_partial_3;

static lv_draw_buf_t triple_psram_full_1;
static lv_draw_buf_t triple_psram_full_2;
static lv_draw_buf_t triple_psram_full_3;


// ============================================================
// COMMON BUFFER SIZE CALCULATION
// ============================================================

static size_t calculate_buffer_size(
    uint32_t *stride,
    uint32_t *height,
    lv_display_render_mode_t mode
) {
    *height =
        (mode == LV_DISPLAY_RENDER_MODE_PARTIAL)
        ? LVGL_Config::LVGL_BUFFER_LINES
        : LVGL_Config::LCD_V_RES;

    *stride = lv_draw_buf_width_to_stride(
        LVGL_Config::LCD_H_RES,
        DISPLAY_PORT_DRAW_COLOR_FORMAT
    );

    return (size_t)(*stride) * (*height);
}


// ============================================================
// DOUBLE BUFFERING IMPLEMENTATION
// ============================================================

static lv_display_t *create_double_display(
    uint32_t memory_caps,
    lv_display_render_mode_t mode,
    const char *description
) {
    ESP_LOGI(TAG, "Initializing double buffering: %s",
             description);

    uint32_t stride = 0;
    uint32_t height = 0;

    size_t buffer_size = calculate_buffer_size(
        &stride,
        &height,
        mode
    );

    // Allocate buffer 1
    void *buf1 = heap_caps_malloc(
        buffer_size,
        memory_caps
    );

    if (buf1 == nullptr) {
        ESP_LOGE(TAG, "Double buffer 1 allocation failed");
        return nullptr;
    }

    // Allocate buffer 2
    void *buf2 = heap_caps_malloc(
        buffer_size,
        memory_caps
    );

    if (buf2 == nullptr) {
        ESP_LOGE(TAG, "Double buffer 2 allocation failed");

        heap_caps_free(buf1);
        return nullptr;
    }

    // Create display
    lv_display_t *disp = lv_display_create(
        LVGL_Config::LCD_H_RES,
        LVGL_Config::LCD_V_RES
    );

    if (disp == nullptr) {
        ESP_LOGE(TAG, "Display creation failed");

        heap_caps_free(buf1);
        heap_caps_free(buf2);

        return nullptr;
    }

    lv_display_set_color_format(
        disp,
        DISPLAY_PORT_DRAW_COLOR_FORMAT
    );

    // Register two raw buffers
    lv_display_set_buffers(
        disp,
        buf1,
        buf2,
        (uint32_t)buffer_size,
        mode
    );

    ESP_LOGI(TAG,
        "Double buffering ready: %s",
        description
    );

    ESP_LOGI(TAG,
        "Stride: %lu | Height: %lu | Size: %u",
        (unsigned long)stride,
        (unsigned long)height,
        (unsigned)buffer_size
    );

    ESP_LOGI(TAG,
        "Total memory: %u bytes",
        (unsigned)(buffer_size * 2)
    );

    return disp;
}


// ============================================================
// TRIPLE BUFFERING IMPLEMENTATION
// ============================================================

static lv_display_t *create_triple_display(
    uint32_t memory_caps,
    lv_display_render_mode_t mode,
    const char *description,
    lv_draw_buf_t *draw_buf1,
    lv_draw_buf_t *draw_buf2,
    lv_draw_buf_t *draw_buf3
) {
    ESP_LOGI(TAG, "Initializing triple buffering: %s",
             description);

    uint32_t stride = 0;
    uint32_t height = 0;

    size_t buffer_size = calculate_buffer_size(
        &stride,
        &height,
        mode
    );

    // Allocate three buffers
    void *buf1 = heap_caps_malloc(
        buffer_size,
        memory_caps
    );

    if (buf1 == nullptr) {
        ESP_LOGE(TAG, "Triple buffer 1 allocation failed");
        return nullptr;
    }

    void *buf2 = heap_caps_malloc(
        buffer_size,
        memory_caps
    );

    if (buf2 == nullptr) {
        ESP_LOGE(TAG, "Triple buffer 2 allocation failed");

        heap_caps_free(buf1);
        return nullptr;
    }

    void *buf3 = heap_caps_malloc(
        buffer_size,
        memory_caps
    );

    if (buf3 == nullptr) {
        ESP_LOGE(TAG, "Triple buffer 3 allocation failed");

        heap_caps_free(buf1);
        heap_caps_free(buf2);

        return nullptr;
    }

    // Create display
    lv_display_t *disp = lv_display_create(
        LVGL_Config::LCD_H_RES,
        LVGL_Config::LCD_V_RES
    );

    if (disp == nullptr) {
        ESP_LOGE(TAG, "Display creation failed");

        heap_caps_free(buf1);
        heap_caps_free(buf2);
        heap_caps_free(buf3);

        return nullptr;
    }

    lv_display_set_color_format(
        disp,
        DISPLAY_PORT_DRAW_COLOR_FORMAT
    );

    // Initialize buffer descriptors
    lv_result_t result1 = lv_draw_buf_init(
        draw_buf1,
        LVGL_Config::LCD_H_RES,
        height,
        DISPLAY_PORT_DRAW_COLOR_FORMAT,
        stride,
        buf1,
        buffer_size
    );

    lv_result_t result2 = lv_draw_buf_init(
        draw_buf2,
        LVGL_Config::LCD_H_RES,
        height,
        DISPLAY_PORT_DRAW_COLOR_FORMAT,
        stride,
        buf2,
        buffer_size
    );

    lv_result_t result3 = lv_draw_buf_init(
        draw_buf3,
        LVGL_Config::LCD_H_RES,
        height,
        DISPLAY_PORT_DRAW_COLOR_FORMAT,
        stride,
        buf3,
        buffer_size
    );

    if (result1 != LV_RESULT_OK ||
        result2 != LV_RESULT_OK ||
        result3 != LV_RESULT_OK) {

        ESP_LOGE(TAG, "Draw buffer initialization failed");

        lv_display_delete(disp);

        heap_caps_free(buf1);
        heap_caps_free(buf2);
        heap_caps_free(buf3);

        return nullptr;
    }

    // Register first and second draw buffers
    lv_display_set_draw_buffers(
        disp,
        draw_buf1,
        draw_buf2
    );

    // Register third draw buffer
    lv_display_set_3rd_draw_buffer(
        disp,
        draw_buf3
    );

    // Set rendering mode
    lv_display_set_render_mode(
        disp,
        mode
    );

    ESP_LOGI(TAG,
        "Triple buffering ready: %s",
        description
    );

    ESP_LOGI(TAG,
        "Stride: %lu | Height: %lu | Size: %u",
        (unsigned long)stride,
        (unsigned long)height,
        (unsigned)buffer_size
    );

    ESP_LOGI(TAG,
        "Total memory: %u bytes",
        (unsigned)(buffer_size * 3)
    );

    return disp;
}


// ============================================================
// DOUBLE BUFFERING - INTERNAL RAM
// ============================================================

lv_display_t *lvgl_init_double_internal_partial(void) {

    return create_double_display(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT | MALLOC_CAP_DMA,
        LV_DISPLAY_RENDER_MODE_PARTIAL,
        "Internal RAM - Partial"
    );
}

lv_display_t *lvgl_init_double_internal_full(void) {

    return create_double_display(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT | MALLOC_CAP_DMA,
        LV_DISPLAY_RENDER_MODE_FULL,
        "Internal RAM - Full"
    );
}


// ============================================================
// DOUBLE BUFFERING - PSRAM
// ============================================================

lv_display_t *lvgl_init_double_psram_partial(void) {

    return create_double_display(
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT | MALLOC_CAP_DMA,
        LV_DISPLAY_RENDER_MODE_PARTIAL,
        "PSRAM - Partial"
    );
}

lv_display_t *lvgl_init_double_psram_full(void) {

    return create_double_display(
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT | MALLOC_CAP_DMA,
        LV_DISPLAY_RENDER_MODE_FULL,
        "PSRAM - Full"
    );
}


// ============================================================
// TRIPLE BUFFERING - INTERNAL RAM
// ============================================================

lv_display_t *lvgl_init_triple_internal_partial(void) {

    return create_triple_display(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT,
        LV_DISPLAY_RENDER_MODE_PARTIAL,
        "Internal RAM - Partial",
        &triple_internal_partial_1,
        &triple_internal_partial_2,
        &triple_internal_partial_3
    );
}

lv_display_t *lvgl_init_triple_internal_full(void) {

    return create_triple_display(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT | MALLOC_CAP_DMA,
        LV_DISPLAY_RENDER_MODE_FULL,
        "Internal RAM - Full",
        &triple_internal_full_1,
        &triple_internal_full_2,
        &triple_internal_full_3
    );
}


// ============================================================
// TRIPLE BUFFERING - PSRAM
// ============================================================

lv_display_t *lvgl_init_triple_psram_partial(void) {

    return create_triple_display(
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT | MALLOC_CAP_DMA,
        LV_DISPLAY_RENDER_MODE_PARTIAL,
        "PSRAM - Partial",
        &triple_psram_partial_1,
        &triple_psram_partial_2,
        &triple_psram_partial_3
    );
}

lv_display_t *lvgl_init_triple_psram_full(void) {

    return create_triple_display(
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT | MALLOC_CAP_DMA,
        LV_DISPLAY_RENDER_MODE_FULL,
        "PSRAM - Full",
        &triple_psram_full_1,
        &triple_psram_full_2,
        &triple_psram_full_3
    );
}


// ============================================================
// PARAMETERIZED RUNTIME VERSIONS (used by display_port)
// ============================================================

static uint32_t runtime_memory_caps(lvgl_buffer_memory memory)
{
    if (memory == lvgl_buffer_memory::PSRAM) {
        return MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT | MALLOC_CAP_DMA;
    }
    return MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT | MALLOC_CAP_DMA;
}

lv_display_t *lvgl_init_double_runtime(uint16_t h_res, uint16_t v_res,
                                       uint16_t buffer_lines, uint8_t buffer_count,
                                       lvgl_buffer_memory memory, lvgl_render_mode render_mode)
{
    // Legacy mode: ignore all params, use single buffer, full frame, no DMA
#if CONFIG_DISPLAY_PORT_BUFFERING_LEGACY
    return create_legacy_display(h_res, v_res, LV_DISPLAY_RENDER_MODE_FULL);
#endif

    if (buffer_count != 2) {
        ESP_LOGE(TAG, "Double buffering requires buffer_count == 2, got %u", buffer_count);
        return nullptr;
    }

    uint32_t stride = 0;
    uint32_t height = 0;
    lv_display_render_mode_t mode =
        (render_mode == lvgl_render_mode::FULL)
        ? LV_DISPLAY_RENDER_MODE_FULL
        : LV_DISPLAY_RENDER_MODE_PARTIAL;

    height = (mode == LV_DISPLAY_RENDER_MODE_PARTIAL) ? buffer_lines : v_res;
    stride = lv_draw_buf_width_to_stride(h_res, DISPLAY_PORT_DRAW_COLOR_FORMAT);
    size_t buffer_size = stride * height;

    uint32_t caps = runtime_memory_caps(memory);

    void *buf1 = heap_caps_malloc(buffer_size, caps);
    if (buf1 == nullptr) {
        ESP_LOGE(TAG, "Double buffer 1 allocation failed");
        return nullptr;
    }

    void *buf2 = heap_caps_malloc(buffer_size, caps);
    if (buf2 == nullptr) {
        ESP_LOGE(TAG, "Double buffer 2 allocation failed");
        heap_caps_free(buf1);
        return nullptr;
    }

    lv_display_t *disp = lv_display_create(h_res, v_res);
    if (disp == nullptr) {
        ESP_LOGE(TAG, "Display creation failed");
        heap_caps_free(buf1);
        heap_caps_free(buf2);
        return nullptr;
    }

    lv_display_set_color_format(disp, DISPLAY_PORT_DRAW_COLOR_FORMAT);
    lv_display_set_buffers(disp, buf1, buf2, (uint32_t)buffer_size, mode);

    ESP_LOGI(TAG, "Double buffering ready: %ux%u, %u lines, %s, %s",
             h_res, v_res, buffer_lines,
             memory == lvgl_buffer_memory::PSRAM ? "PSRAM" : "internal",
             render_mode == lvgl_render_mode::FULL ? "full" : "partial");

    return disp;
}

lv_display_t *lvgl_init_triple_runtime(uint16_t h_res, uint16_t v_res,
                                       uint16_t buffer_lines, uint8_t buffer_count,
                                       lvgl_buffer_memory memory, lvgl_render_mode render_mode)
{
    // Legacy mode: ignore all params, use single buffer, full frame, no DMA
#if CONFIG_DISPLAY_PORT_BUFFERING_LEGACY
    return create_legacy_display(h_res, v_res, LV_DISPLAY_RENDER_MODE_FULL);
#endif

    if (buffer_count != 3) {
        ESP_LOGE(TAG, "Triple buffering requires buffer_count == 3, got %u", buffer_count);
        return nullptr;
    }

    uint32_t stride = 0;
    uint32_t height = 0;
    lv_display_render_mode_t mode =
        (render_mode == lvgl_render_mode::FULL)
        ? LV_DISPLAY_RENDER_MODE_FULL
        : LV_DISPLAY_RENDER_MODE_PARTIAL;

    height = (mode == LV_DISPLAY_RENDER_MODE_PARTIAL) ? buffer_lines : v_res;
    stride = lv_draw_buf_width_to_stride(h_res, DISPLAY_PORT_DRAW_COLOR_FORMAT);
    size_t buffer_size = stride * height;

    uint32_t caps = runtime_memory_caps(memory);

    void *buf1 = heap_caps_malloc(buffer_size, caps);
    void *buf2 = heap_caps_malloc(buffer_size, caps);
    void *buf3 = heap_caps_malloc(buffer_size, caps);
    if (buf1 == nullptr || buf2 == nullptr || buf3 == nullptr) {
        ESP_LOGE(TAG, "Triple buffer allocation failed");
        if (buf1) heap_caps_free(buf1);
        if (buf2) heap_caps_free(buf2);
        if (buf3) heap_caps_free(buf3);
        return nullptr;
    }

    lv_display_t *disp = lv_display_create(h_res, v_res);
    if (disp == nullptr) {
        ESP_LOGE(TAG, "Display creation failed");
        heap_caps_free(buf1);
        heap_caps_free(buf2);
        heap_caps_free(buf3);
        return nullptr;
    }

    lv_display_set_color_format(disp, DISPLAY_PORT_DRAW_COLOR_FORMAT);

    lv_draw_buf_t *db1 = new lv_draw_buf_t();
    lv_draw_buf_t *db2 = new lv_draw_buf_t();
    lv_draw_buf_t *db3 = new lv_draw_buf_t();
    if (db1 == nullptr || db2 == nullptr || db3 == nullptr) {
        ESP_LOGE(TAG, "Draw buffer descriptor allocation failed");
        delete db1; delete db2; delete db3;
        lv_display_delete(disp);
        heap_caps_free(buf1);
        heap_caps_free(buf2);
        heap_caps_free(buf3);
        return nullptr;
    }

    if (lv_draw_buf_init(db1, h_res, height, DISPLAY_PORT_DRAW_COLOR_FORMAT, stride, buf1, buffer_size) != LV_RESULT_OK ||
        lv_draw_buf_init(db2, h_res, height, DISPLAY_PORT_DRAW_COLOR_FORMAT, stride, buf2, buffer_size) != LV_RESULT_OK ||
        lv_draw_buf_init(db3, h_res, height, DISPLAY_PORT_DRAW_COLOR_FORMAT, stride, buf3, buffer_size) != LV_RESULT_OK) {
        ESP_LOGE(TAG, "Draw buffer initialization failed");
        delete db1; delete db2; delete db3;
        lv_display_delete(disp);
        heap_caps_free(buf1);
        heap_caps_free(buf2);
        heap_caps_free(buf3);
        return nullptr;
    }

    lv_display_set_draw_buffers(disp, db1, db2);
    lv_display_set_3rd_draw_buffer(disp, db3);
    lv_display_set_render_mode(disp, mode);

    ESP_LOGI(TAG, "Triple buffering ready: %ux%u, %u lines, %s, %s",
             h_res, v_res, buffer_lines,
             memory == lvgl_buffer_memory::PSRAM ? "PSRAM" : "internal",
             render_mode == lvgl_render_mode::FULL ? "full" : "partial");

    return disp;
}
