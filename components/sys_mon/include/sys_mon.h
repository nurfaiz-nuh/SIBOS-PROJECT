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
} sys_mon_littlefs_stats_t;

/* Keep these values aligned with the task-creation arguments in main.cpp/core0_task.c and terminal_command.c. */
#define SYS_MON_CORE0_TASK_STACK_SIZE_BYTES 8192U
#define SYS_MON_CORE1_TASK_STACK_SIZE_BYTES 16384U
#define SYS_MON_TERMINAL_TASK_STACK_SIZE_BYTES 6144U
#define SYS_MON_CONTROL_SWITCH_STACK_SIZE_BYTES 3072U
#define SYS_MON_CONTROL_BUZZER_STACK_SIZE_BYTES 2048U

typedef enum {
    SYS_MON_TASK_CORE0 = 0,
    SYS_MON_TASK_CORE1,
    SYS_MON_TASK_HTTPD,
    SYS_MON_TASK_TERMINAL_USB,
    SYS_MON_TASK_TERMINAL_WEB,
    SYS_MON_TASK_CONTROL_SWITCH,
    SYS_MON_TASK_CONTROL_BUZZER,
    SYS_MON_TASK_COUNT
} sys_mon_task_id_t;

typedef struct {
    bool valid;
    uint32_t total_bytes;
    uint32_t minimum_free_bytes;
    uint32_t peak_used_bytes;
} sys_mon_task_stack_stats_t;

typedef struct {
    sys_mon_task_stack_stats_t core0_stack;
    sys_mon_task_stack_stats_t core1_stack;
    sys_mon_task_stack_stats_t httpd_stack;
    sys_mon_task_stack_stats_t terminal_usb_stack;
    sys_mon_task_stack_stats_t terminal_web_stack;
    sys_mon_task_stack_stats_t control_switch_stack;
    sys_mon_task_stack_stats_t control_buzzer_stack;
} sys_mon_task_stack_snapshot_t;

/**
 * @brief Read-only system resource snapshot.
 *
 * SRAM values describe allocatable internal 8-bit heap, not total physical
 * SRAM. PSRAM values describe the allocatable SPIRAM heap. NVS usage is
 * measured in NVS entries, not bytes. SD and LittleFS capacities are valid
 * only while their filesystems are already mounted; collection never mounts
 * or formats media.
 */
typedef struct {
    uint32_t uptime_seconds;
    sys_mon_heap_stats_t internal_sram;
    sys_mon_heap_stats_t psram;
    sys_mon_heap_stats_t internal_dma;
    sys_mon_nvs_stats_t nvs;
    sys_mon_sd_stats_t sd;
    sys_mon_littlefs_stats_t littlefs;
    sys_mon_task_stack_snapshot_t task_stacks;
} sys_mon_snapshot_t;

/**
 * @brief Collect memory, NVS, uptime, SD and internal LittleFS statistics.
 *
 * A failure in one subsystem only marks that subsystem invalid; other
 * statistics are still collected. This function never attempts a filesystem mount.
 */
esp_err_t sys_mon_collect(sys_mon_snapshot_t *out,
                          bool sd_enabled,
                          bool sd_mounted,
                          const char *sd_mount_point);

/**
 * @brief Sample the calling task's historical minimum free stack space.
 *
 * The caller must identify itself and pass the same allocation size used
 * when its FreeRTOS task was created. ESP-IDF reports this watermark in bytes.
 */
void sys_mon_sample_current_task_stack(sys_mon_task_id_t task,
                                        uint32_t stack_size_bytes);

#ifdef __cplusplus
}
#endif
