#ifndef STORAGE_MANAGER_H
#define STORAGE_MANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

#define STORAGE_MANAGER_SD_MOUNT_POINT  "/sdcard"
#define STORAGE_MANAGER_FLASH_MOUNT_POINT "/littlefs"
#define STORAGE_MANAGER_FLASH_PARTITION "storage"
#define STORAGE_MANAGER_FLASH_PATH_MAX 256U
#define STORAGE_MANAGER_FLASH_PREVIEW_MAX_FILE_BYTES (64ULL * 1024ULL)
#define STORAGE_MANAGER_SD_PATH_MAX     128U
#define STORAGE_MANAGER_ENTRY_NAME_MAX  256U
#define STORAGE_MANAGER_ENTRY_LIMIT    64U
/* Preview reads are intentionally tiny, even when the SD file is large. */
#define STORAGE_MANAGER_SD_PREVIEW_MAX_FILE_BYTES (64ULL * 1024ULL)
#define STORAGE_MANAGER_SD_PREVIEW_BYTES          1024U
/* Future file transfer endpoints must stream in chunks and enforce this cap. */
#define STORAGE_MANAGER_SD_TRANSFER_MAX_BYTES     (8ULL * 1024ULL * 1024ULL)
#define STORAGE_MANAGER_SD_TRANSFER_CHUNK_BYTES   1024U
#define STORAGE_MANAGER_NVS_PARTITION   "nvs"

typedef enum {
    STORAGE_ENTRY_SD_DIRECTORY = 0,
    STORAGE_ENTRY_SD_FILE,
    STORAGE_ENTRY_NVS_NAMESPACE,
    STORAGE_ENTRY_NVS_KEY,
    STORAGE_ENTRY_FLASH_DIRECTORY,
    STORAGE_ENTRY_FLASH_FILE,
} storage_entry_type_t;

typedef struct {
    char name[STORAGE_MANAGER_ENTRY_NAME_MAX];
    storage_entry_type_t type;
    uint64_t size_bytes;
    nvs_type_t nvs_type;
} storage_manager_entry_t;

/* Persistent append handle for a single SD file. The stream is owned by the storage manager. */
typedef struct {
    void *stream;
} storage_manager_sd_append_file_t;

typedef struct {
    size_t used_entries;
    size_t free_entries;
    size_t available_entries;
    size_t total_entries;
    size_t namespace_count;
} storage_manager_nvs_stats_t;

/* Initialize the internal LittleFS mount and shared LittleFS/SD locks before any storage users start. */
esp_err_t storage_manager_init(void);
/* Serialize access to the single FATFS volume across telemetry and HTTP. */
esp_err_t storage_manager_sd_io_lock(TickType_t timeout_ticks);
void storage_manager_sd_io_unlock(void);

/* Explicitly erases/formats the internal flash partition. Never called during boot or a normal mount. */
esp_err_t storage_manager_flash_format(void);
/* True only when the labelled LittleFS partition is mounted. */
bool storage_manager_flash_is_mounted(void);
esp_err_t storage_manager_flash_io_lock(TickType_t timeout_ticks);
void storage_manager_flash_io_unlock(void);
esp_err_t storage_manager_flash_list(const char *relative_path,
                                     storage_manager_entry_t *entries,
                                     size_t capacity,
                                     size_t *count,
                                     bool *truncated);
esp_err_t storage_manager_flash_read_preview(const char *relative_path,
                                              char *preview,
                                              size_t preview_size,
                                              uint64_t *file_size);

/* Mounts SPI3 SDSPI/FATFS on demand after an internal-DMA headroom check; retries are backoff-limited. Existing media is never formatted. */
esp_err_t storage_manager_sd_ensure_mounted(void);
/* Create a relative directory path and its missing parents. */
esp_err_t storage_manager_sd_ensure_directory(const char *relative_path);
/* Open an append-only SD file once; creates its header only when the file is empty. */
esp_err_t storage_manager_sd_append_file_open(const char *relative_path,
                                               const char *header,
                                               storage_manager_sd_append_file_t *file);
/* Append and flush one batch while briefly holding the shared SD filesystem lock. */
esp_err_t storage_manager_sd_append_file_write(storage_manager_sd_append_file_t *file,
                                                const char *text,
                                                size_t text_length,
                                                size_t *written_bytes);
/* Close a persistent append handle. Safe to call on an already-closed handle. */
esp_err_t storage_manager_sd_append_file_close(storage_manager_sd_append_file_t *file);
/* Append text and optionally create a CSV header in a new/empty file. */
esp_err_t storage_manager_sd_append_text(const char *relative_path,
                                         const char *header,
                                         const char *text,
                                         size_t text_length,
                                         size_t *written_bytes);
/* In the early-mount diagnostic, performs and caches exactly one boot-time attempt. */
esp_err_t storage_manager_sd_early_mount(void);
bool storage_manager_sd_is_enabled(void);
bool storage_manager_sd_is_mounted(void);
/* Cached SD capacity; refresh is rate-limited and never waits for active I/O. */
esp_err_t storage_manager_sd_get_info_cached(uint64_t *total_bytes,
                                             uint64_t *free_bytes,
                                             bool *valid);
void storage_manager_sd_stats_invalidate(void);

/* Empty relative_path selects the SD-card root. */
esp_err_t storage_manager_sd_list(const char *relative_path,
                                  storage_manager_entry_t *entries,
                                  size_t capacity,
                                  size_t *count,
                                  bool *truncated);

/* Text-only, bounded preview. Refuses files larger than the preview cap;
 * binary file contents are never returned. */
esp_err_t storage_manager_sd_read_preview(const char *relative_path,
                                          char *preview,
                                          size_t preview_size,
                                          uint64_t *file_size);

/* Caller verifies the six-digit PIN through web_auth before unlocking. */
esp_err_t storage_manager_nvs_unlock(bool pin_verified);
void storage_manager_nvs_lock(void);
bool storage_manager_nvs_is_unlocked(void);
esp_err_t storage_manager_nvs_get_stats(storage_manager_nvs_stats_t *stats);
esp_err_t storage_manager_nvs_list_namespaces(storage_manager_entry_t *entries,
                                               size_t capacity,
                                               size_t *count,
                                               bool *truncated);
esp_err_t storage_manager_nvs_list_keys(const char *namespace_name,
                                        storage_manager_entry_t *entries,
                                        size_t capacity,
                                        size_t *count,
                                        bool *truncated);
esp_err_t storage_manager_nvs_read_value(const char *namespace_name,
                                         const char *key,
                                         char *value,
                                         size_t value_size,
                                         uint64_t *stored_size,
                                         nvs_type_t *type);
const char *storage_manager_nvs_type_name(nvs_type_t type);

#ifdef __cplusplus
}
#endif

#endif /* STORAGE_MANAGER_H */
