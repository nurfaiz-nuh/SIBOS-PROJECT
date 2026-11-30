/*
 * LVGL allocator backed by PSRAM on ESP32-S3.
 *
 * LVGL's C-library allocator ultimately calls malloc(), which follows the
 * project's global SPIRAM_MALLOC_ALWAYSINTERNAL policy. That policy is useful
 * for general firmware allocations but can put the many small LVGL object
 * allocations into scarce internal RAM. This allocator explicitly prefers
 * byte-addressable PSRAM and uses internal RAM only as a fallback.
 */

#include "lvgl.h"

#if LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM

#include <stddef.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_memory_utils.h"

#define LVGL_PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define LVGL_INTERNAL_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

void lv_mem_init(void)
{
    /* ESP-IDF heap_caps manages and initializes the backing heaps. */
}

void lv_mem_deinit(void)
{
    /* LVGL does not own the ESP-IDF heaps. */
}

lv_mem_pool_t lv_mem_add_pool(void *mem, size_t bytes)
{
    (void)mem;
    (void)bytes;
    return NULL;
}

void lv_mem_remove_pool(lv_mem_pool_t pool)
{
    (void)pool;
}

void *lv_malloc_core(size_t size)
{
    if (size == 0U) {
        return NULL;
    }

    void *ptr = heap_caps_malloc(size, LVGL_PSRAM_CAPS);
    if (ptr == NULL) {
        ptr = heap_caps_malloc(size, LVGL_INTERNAL_CAPS);
    }
    return ptr;
}

void *lv_realloc_core(void *ptr, size_t new_size)
{
    if (ptr == NULL) {
        return lv_malloc_core(new_size);
    }

    if (new_size == 0U) {
        heap_caps_free(ptr);
        return NULL;
    }

    /* Keep a block in the heap that originally owns it. */
    const uint32_t caps = esp_ptr_external_ram(ptr)
        ? LVGL_PSRAM_CAPS
        : LVGL_INTERNAL_CAPS;
    return heap_caps_realloc(ptr, new_size, caps);
}

void lv_free_core(void *ptr)
{
    if (ptr != NULL) {
        heap_caps_free(ptr);
    }
}

void lv_mem_monitor_core(lv_mem_monitor_t *mon)
{
    if (mon == NULL) {
        return;
    }

    memset(mon, 0, sizeof(*mon));

    /* Report the primary LVGL heap (PSRAM). */
    mon->total_size = heap_caps_get_total_size(LVGL_PSRAM_CAPS);
    mon->free_size = heap_caps_get_free_size(LVGL_PSRAM_CAPS);
    mon->free_biggest_size =
        heap_caps_get_largest_free_block(LVGL_PSRAM_CAPS);

    if (mon->total_size != 0U) {
        const size_t used = mon->total_size - mon->free_size;
        mon->used_pct = (uint8_t)((used * 100U) / mon->total_size);
    }

    if (mon->free_size != 0U) {
        const size_t largest = mon->free_biggest_size;
        mon->frag_pct = (uint8_t)(100U -
            ((largest * 100U) / mon->free_size));
    }
}

lv_result_t lv_mem_test_core(void)
{
    void *probe = lv_malloc_core(32U);
    if (probe == NULL) {
        return LV_RESULT_INVALID;
    }

    memset(probe, 0xA5, 32U);
    lv_free_core(probe);
    return LV_RESULT_OK;
}

#endif /* LV_USE_STDLIB_MALLOC == LV_STDLIB_CUSTOM */
