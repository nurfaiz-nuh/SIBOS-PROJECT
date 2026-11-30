#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool valid;
    uint64_t total_bytes;
    uint64_t free_bytes;
    uint64_t minimum_free_bytes;
    uint64_t largest_free_block_bytes;
} sys_mon_heap_stats_t;

typedef struct {
    bool valid;
    uint64_t partition_size_bytes;
    uint32_t used_entries;
    uint32_t free_entries;
    uint32_t available_entries;
    uint32_t total_entries;
    uint32_t namespace_count;
} sys_mon_nvs_stats_t;

typedef struct {
    bool enabled;
    bool mounted;
    bool valid;
    uint64_t total_bytes;
    uint64_t free_bytes;
} sys_mon_sd_stats_t;

typedef struct {
    bool partition_present;
    bool mounted;
    bool valid;
    uint64_t partition_size_bytes;
    uint64_t total_bytes;
    uint64_t used_bytes;
    uint64_t free_bytes;
} sys_mon_spiffs_stats_t;

/**
 * @brief Read-only system resource snapshot.
 *
 * SRAM values describe allocatable internal 8-bit heap, not total physical
 * SRAM. PSRAM values describe the allocatable SPIRAM heap. NVS usage is
 * measured in NVS entries, not bytes. SD capacity is valid only while the
 * filesystem is already mounted; collection never mounts or formats media.
 */
typedef struct {
    uint32_t uptime_seconds;
    sys_mon_heap_stats_t internal_sram;
    sys_mon_heap_stats_t psram;
    sys_mon_nvs_stats_t nvs;
    sys_mon_sd_stats_t sd;
    sys_mon_spiffs_stats_t spiffs;
} sys_mon_snapshot_t;

/**
 * @brief Collect memory, NVS, uptime, and optional SD filesystem statistics.
 *
 * A failure in one subsystem only marks that subsystem invalid; other
 * statistics are still collected. This function never attempts an SD mount.
 */
esp_err_t sys_mon_collect(sys_mon_snapshot_t *out,
                          bool sd_enabled,
                          bool sd_mounted,
                          const char *sd_mount_point);

#ifdef __cplusplus
}
#endif
