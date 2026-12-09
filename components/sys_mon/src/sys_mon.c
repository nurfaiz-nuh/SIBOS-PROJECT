#include "sys_mon.h"

#include <stddef.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "storage_manager.h"
#include "esp_littlefs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define NVS_PARTITION_LABEL "nvs"

static sys_mon_task_stack_stats_t s_task_stack_stats[SYS_MON_TASK_COUNT];
static portMUX_TYPE s_task_stack_mux = portMUX_INITIALIZER_UNLOCKED;

void sys_mon_sample_current_task_stack(sys_mon_task_id_t task,
                                        uint32_t stack_size_bytes)
{
    if (task < SYS_MON_TASK_CORE0 || task >= SYS_MON_TASK_COUNT ||
        stack_size_bytes == 0U) {
        return;
    }

    /* ESP-IDF's FreeRTOS port returns this watermark in bytes. */
    const uint32_t minimum_free_bytes =
        (uint32_t)uxTaskGetStackHighWaterMark(NULL);
    if (minimum_free_bytes > stack_size_bytes) {
        return;
    }

    const sys_mon_task_stack_stats_t sample = {
        .valid = true,
        .total_bytes = stack_size_bytes,
        .minimum_free_bytes = minimum_free_bytes,
        .peak_used_bytes = stack_size_bytes - minimum_free_bytes,
    };

    portENTER_CRITICAL(&s_task_stack_mux);
    s_task_stack_stats[task] = sample;
    portEXIT_CRITICAL(&s_task_stack_mux);
}

static void collect_task_stacks(sys_mon_task_stack_snapshot_t *out)
{
    if (out == NULL) return;
    portENTER_CRITICAL(&s_task_stack_mux);
    out->core0_stack = s_task_stack_stats[SYS_MON_TASK_CORE0];
    out->core1_stack = s_task_stack_stats[SYS_MON_TASK_CORE1];
    out->httpd_stack = s_task_stack_stats[SYS_MON_TASK_HTTPD];
    out->terminal_usb_stack = s_task_stack_stats[SYS_MON_TASK_TERMINAL_USB];
    out->terminal_web_stack = s_task_stack_stats[SYS_MON_TASK_TERMINAL_WEB];
    out->control_switch_stack = s_task_stack_stats[SYS_MON_TASK_CONTROL_SWITCH];
    out->control_buzzer_stack = s_task_stack_stats[SYS_MON_TASK_CONTROL_BUZZER];
    portEXIT_CRITICAL(&s_task_stack_mux);
}

static void collect_heap(sys_mon_heap_stats_t *out, uint32_t capabilities)
{
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));

    const size_t total = heap_caps_get_total_size(capabilities);
    if (total == 0U) return;

    out->total_bytes = (uint64_t)total;
    out->free_bytes = (uint64_t)heap_caps_get_free_size(capabilities);
    out->minimum_free_bytes =
        (uint64_t)heap_caps_get_minimum_free_size(capabilities);
    out->largest_free_block_bytes =
        (uint64_t)heap_caps_get_largest_free_block(capabilities);
    out->valid = true;
}

static void collect_nvs(sys_mon_nvs_stats_t *out)
{
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));

    const esp_partition_t *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS,
        NVS_PARTITION_LABEL);
    if (partition != NULL) {
        out->partition_size_bytes = (uint64_t)partition->size;
    }

    nvs_stats_t stats = {0};
    if (nvs_get_stats(NVS_PARTITION_LABEL, &stats) != ESP_OK) return;

    out->used_entries = (uint32_t)stats.used_entries;
    out->free_entries = (uint32_t)stats.free_entries;
    out->available_entries = (uint32_t)stats.available_entries;
    out->total_entries = (uint32_t)stats.total_entries;
    out->namespace_count = (uint32_t)stats.namespace_count;
    out->valid = true;
}

static void collect_littlefs(sys_mon_littlefs_stats_t *out)
{
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));

    const esp_partition_t *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_LITTLEFS, "storage");
    if (partition == NULL) return;

    out->partition_present = true;
    out->partition_size_bytes = (uint64_t)partition->size;

    size_t total_bytes = 0U;
    size_t used_bytes = 0U;
    if (esp_littlefs_info("storage", &total_bytes, &used_bytes) != ESP_OK) return;

    out->mounted = true;
    if (total_bytes == 0U || used_bytes > total_bytes) return;
    out->total_bytes = (uint64_t)total_bytes;
    out->used_bytes = (uint64_t)used_bytes;
    out->free_bytes = (uint64_t)(total_bytes - used_bytes);
    out->valid = true;
}

static void collect_sd(sys_mon_sd_stats_t *out, bool enabled, bool mounted,
                       const char *mount_point)
{
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->enabled = enabled;
    out->mounted = enabled && mounted;

    if (!out->mounted || mount_point == NULL || mount_point[0] == '\0') return;

    uint64_t total_bytes = 0U;
    uint64_t free_bytes = 0U;
    bool stats_valid = false;
    (void)storage_manager_sd_get_info_cached(
        &total_bytes, &free_bytes, &stats_valid);
    if (!stats_valid) return;

    out->total_bytes = total_bytes;
    out->free_bytes = free_bytes;
    out->valid = total_bytes > 0U && free_bytes <= total_bytes;
}

esp_err_t sys_mon_collect(sys_mon_snapshot_t *out, bool sd_enabled,
                          bool sd_mounted, const char *sd_mount_point)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));

    const int64_t uptime_us = esp_timer_get_time();
    if (uptime_us > 0) {
        const uint64_t seconds = (uint64_t)uptime_us / 1000000ULL;
        out->uptime_seconds = seconds > UINT32_MAX
                                  ? UINT32_MAX : (uint32_t)seconds;
    }

    collect_heap(&out->internal_sram, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    collect_heap(&out->psram, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    collect_heap(&out->internal_dma, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    collect_nvs(&out->nvs);
    collect_sd(&out->sd, sd_enabled, sd_mounted, sd_mount_point);
    collect_littlefs(&out->littlefs);
    collect_task_stacks(&out->task_stacks);
    return ESP_OK;
}
