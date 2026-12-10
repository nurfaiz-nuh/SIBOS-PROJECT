#include "storage_manager.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include "project_config.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_vfs_fat.h"
#include "esp_partition.h"
#include "nvs_flash.h"
#include "esp_littlefs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static volatile bool s_nvs_unlocked;
static SemaphoreHandle_t s_flash_io_mutex;
static bool s_flash_mounted;
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
static SemaphoreHandle_t s_sd_io_mutex;
#define STORAGE_SD_MOUNT_MIN_INTERNAL_DMA_FREE_BYTES       4096U
#define STORAGE_SD_MOUNT_MIN_INTERNAL_DMA_LARGEST_BYTES    1024U
#define STORAGE_SD_MOUNT_RETRY_INITIAL_MS                  5000U
#define STORAGE_SD_MOUNT_RETRY_MAX_MS                     60000U
#define STORAGE_SD_MOUNT_DEFER_LOG_INTERVAL_US (10LL * 1000LL * 1000LL)
#define STORAGE_SD_INFO_REFRESH_INTERVAL_US    (30LL * 1000LL * 1000LL)
#define STORAGE_SD_INFO_RETRY_INTERVAL_US       (5LL * 1000LL * 1000LL)
static int64_t s_sd_mount_retry_at_us;
static int64_t s_sd_last_memory_defer_log_us;
static uint32_t s_sd_mount_retry_delay_ms;
static portMUX_TYPE s_sd_stats_mux = portMUX_INITIALIZER_UNLOCKED;
static uint64_t s_sd_cached_total_bytes;
static uint64_t s_sd_cached_free_bytes;
static int64_t s_sd_stats_last_success_us;
static int64_t s_sd_stats_last_attempt_us;
static bool s_sd_stats_cache_valid;
static bool s_sd_stats_dirty = true;
#endif
#if SIBOS_CFG_STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT
static bool s_sd_early_mount_attempted;
static esp_err_t s_sd_early_mount_result = ESP_ERR_INVALID_STATE;
#endif

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
#include "sd_card.h"
#endif

static const char *TAG = "storage_manager";

#if defined(CONFIG_STORAGE_AUTO_FORMAT_BLANK_LITTLEFS) && \
    CONFIG_STORAGE_AUTO_FORMAT_BLANK_LITTLEFS
#define STORAGE_LITTLEFS_BLANK_SCAN_CHUNK_BYTES 4096U

/*
 * A new ESP-IDF flash image has an erased (0xFF) LittleFS partition. Inspect
 * the complete partition before formatting. Read it in small chunks instead
 * of mapping the whole partition: large mmap requests may exceed the ESP32-S3
 * flash MMU virtual-address window.
 *
 * Any non-erased byte preserves the existing contents (including legacy
 * SPIFFS data or damaged data). Read/allocation failures also fail closed.
 */
static void storage_manager_initialize_blank_littlefs(void)
{
    const esp_partition_t *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_LITTLEFS,
        STORAGE_MANAGER_FLASH_PARTITION);
    if (partition == NULL || partition->size == 0U) {
        ESP_LOGW(TAG, "Cannot inspect blank LittleFS: partition '%s' was not found",
                 STORAGE_MANAGER_FLASH_PARTITION);
        return;
    }

    uint8_t *scan_buffer = (uint8_t *)heap_caps_malloc(
        STORAGE_LITTLEFS_BLANK_SCAN_CHUNK_BYTES,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (scan_buffer == NULL) {
        ESP_LOGW(TAG, "Cannot inspect blank LittleFS: could not allocate scan buffer");
        return;
    }

    bool partition_is_blank = true;
    size_t first_nonblank_offset = 0U;
    uint8_t first_nonblank_value = 0xFFU;

    for (size_t offset = 0U; offset < partition->size;) {
        size_t bytes_to_read = partition->size - offset;
        if (bytes_to_read > STORAGE_LITTLEFS_BLANK_SCAN_CHUNK_BYTES) {
            bytes_to_read = STORAGE_LITTLEFS_BLANK_SCAN_CHUNK_BYTES;
        }

        const esp_err_t read_error = esp_partition_read(
            partition, offset, scan_buffer, bytes_to_read);
        if (read_error != ESP_OK) {
            heap_caps_free(scan_buffer);
            ESP_LOGW(TAG,
                     "Cannot inspect blank LittleFS at offset 0x%08lx: %s; "
                     "partition was left untouched",
                     (unsigned long)offset, esp_err_to_name(read_error));
            return;
        }

        for (size_t index = 0U; index < bytes_to_read; ++index) {
            if (scan_buffer[index] != 0xFFU) {
                partition_is_blank = false;
                first_nonblank_offset = offset + index;
                first_nonblank_value = scan_buffer[index];
                break;
            }
        }

        if (!partition_is_blank) {
            break;
        }
        offset += bytes_to_read;
    }

    heap_caps_free(scan_buffer);

    if (!partition_is_blank) {
        ESP_LOGW(TAG,
                 "LittleFS partition is not blank (first programmed byte at "
                 "offset 0x%08lx = 0x%02x); preserving existing contents",
                 (unsigned long)first_nonblank_offset,
                 (unsigned)first_nonblank_value);
        return;
    }

    ESP_LOGI(TAG,
             "Entire internal LittleFS partition is erased; initializing it");
    const esp_err_t error = esp_littlefs_format(STORAGE_MANAGER_FLASH_PARTITION);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not initialize blank LittleFS partition: %s",
                 esp_err_to_name(error));
    }
}
#endif

esp_err_t storage_manager_init(void)
{
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (s_sd_io_mutex == NULL) {
        s_sd_io_mutex = xSemaphoreCreateMutex();
        if (s_sd_io_mutex == NULL) return ESP_ERR_NO_MEM;
    }
#endif
    if (s_flash_io_mutex == NULL) {
        s_flash_io_mutex = xSemaphoreCreateMutex();
        if (s_flash_io_mutex == NULL) return ESP_ERR_NO_MEM;
    }
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    /* Start this independently of LittleFS state; the mounted fast path below
     * must not bypass the periodic onboard WS2812 blanking task. */
    const esp_err_t rgb_led_error = sd_shared_rgb_led_start();
    if (rgb_led_error == ESP_OK) {
        ESP_LOGI(TAG, "Periodic shared SD-CS/WS2812 blanking task started");
    } else {
        ESP_LOGW(TAG, "Could not start shared SD-CS/RGB-LED task: %s",
                 esp_err_to_name(rgb_led_error));
    }
#endif

    if (s_flash_mounted || esp_littlefs_mounted(STORAGE_MANAGER_FLASH_PARTITION)) {
        s_flash_mounted = true;
        return ESP_OK;
    }

#if defined(CONFIG_STORAGE_AUTO_FORMAT_BLANK_LITTLEFS) && \
    CONFIG_STORAGE_AUTO_FORMAT_BLANK_LITTLEFS
    storage_manager_initialize_blank_littlefs();
#endif

    const esp_vfs_littlefs_conf_t flash_config = {
        .base_path = STORAGE_MANAGER_FLASH_MOUNT_POINT,
        .partition_label = STORAGE_MANAGER_FLASH_PARTITION,
        .format_if_mount_failed = false,
        .read_only = false,
        .dont_mount = false,
        .grow_on_mount = false,
    };
    const esp_err_t flash_error = esp_vfs_littlefs_register(&flash_config);
    if (flash_error == ESP_OK) {
        s_flash_mounted = true;
        size_t total_bytes = 0U;
        size_t used_bytes = 0U;
        if (esp_littlefs_info(STORAGE_MANAGER_FLASH_PARTITION,
                              &total_bytes, &used_bytes) == ESP_OK) {
            ESP_LOGI("storage_manager",
                     "Internal LittleFS mounted at %s: %u/%u bytes used",
                     STORAGE_MANAGER_FLASH_MOUNT_POINT,
                     (unsigned)used_bytes, (unsigned)total_bytes);
        } else {
            ESP_LOGI("storage_manager", "Internal LittleFS mounted at %s",
                     STORAGE_MANAGER_FLASH_MOUNT_POINT);
        }
    } else {
        s_flash_mounted = false;
        ESP_LOGW("storage_manager",
                 "Internal LittleFS mount failed (%s); partition was NOT formatted. "
                 "Existing SPIFFS data, if any, remains untouched.",
                 esp_err_to_name(flash_error));
    }
    return ESP_OK;
}

bool storage_manager_flash_is_mounted(void)
{
    s_flash_mounted = esp_littlefs_mounted(STORAGE_MANAGER_FLASH_PARTITION);
    return s_flash_mounted;
}

esp_err_t storage_manager_flash_io_lock(TickType_t timeout_ticks)
{
    if (!storage_manager_flash_is_mounted() || s_flash_io_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return xSemaphoreTake(s_flash_io_mutex, timeout_ticks) == pdTRUE
               ? ESP_OK : ESP_ERR_TIMEOUT;
}

void storage_manager_flash_io_unlock(void)
{
    if (s_flash_io_mutex != NULL) {
        (void)xSemaphoreGive(s_flash_io_mutex);
    }
}

esp_err_t storage_manager_flash_format(void)
{
    if (s_flash_io_mutex == NULL) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_flash_io_mutex, pdMS_TO_TICKS(10000)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if (storage_manager_flash_is_mounted()) {
        (void)xSemaphoreGive(s_flash_io_mutex);
        return ESP_ERR_INVALID_STATE;
    }

    /* This is deliberately a separate, explicit operation. Mounting never formats. */
    esp_err_t error = esp_littlefs_format(STORAGE_MANAGER_FLASH_PARTITION);
    if (error == ESP_OK) {
        const esp_vfs_littlefs_conf_t flash_config = {
            .base_path = STORAGE_MANAGER_FLASH_MOUNT_POINT,
            .partition_label = STORAGE_MANAGER_FLASH_PARTITION,
            .format_if_mount_failed = false,
            .read_only = false,
            .dont_mount = false,
            .grow_on_mount = false,
        };
        error = esp_vfs_littlefs_register(&flash_config);
    }
    s_flash_mounted = error == ESP_OK;
    (void)xSemaphoreGive(s_flash_io_mutex);
    if (error == ESP_OK) {
        ESP_LOGW("storage_manager",
                 "Internal flash partition '%s' was explicitly formatted as LittleFS",
                 STORAGE_MANAGER_FLASH_PARTITION);
    }
    return error;
}

esp_err_t storage_manager_sd_io_lock(TickType_t timeout_ticks)
{
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (s_sd_io_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return xSemaphoreTake(s_sd_io_mutex, timeout_ticks) == pdTRUE
               ? ESP_OK : ESP_ERR_TIMEOUT;
#else
    (void)timeout_ticks;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

void storage_manager_sd_io_unlock(void)
{
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (s_sd_io_mutex != NULL) {
        (void)xSemaphoreGive(s_sd_io_mutex);
    }
#endif
}

void storage_manager_sd_stats_invalidate(void)
{
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    portENTER_CRITICAL(&s_sd_stats_mux);
    s_sd_stats_dirty = true;
    /* Let the next system snapshot request the refresh immediately. */
    s_sd_stats_last_attempt_us = 0;
    portEXIT_CRITICAL(&s_sd_stats_mux);
#endif
}

esp_err_t storage_manager_sd_get_info_cached(uint64_t *total_bytes,
                                             uint64_t *free_bytes,
                                             bool *valid)
{
    if (total_bytes == NULL || free_bytes == NULL || valid == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *total_bytes = 0U;
    *free_bytes = 0U;
    *valid = false;

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (!sd_card_is_mounted()) {
        portENTER_CRITICAL(&s_sd_stats_mux);
        s_sd_cached_total_bytes = 0U;
        s_sd_cached_free_bytes = 0U;
        s_sd_stats_cache_valid = false;
        s_sd_stats_dirty = true;
        s_sd_stats_last_success_us = 0;
        s_sd_stats_last_attempt_us = 0;
        portEXIT_CRITICAL(&s_sd_stats_mux);
        return ESP_ERR_INVALID_STATE;
    }

    const int64_t now_us = esp_timer_get_time();
    bool refresh_due = false;
    portENTER_CRITICAL(&s_sd_stats_mux);
    if (s_sd_stats_dirty || !s_sd_stats_cache_valid) {
        refresh_due = s_sd_stats_last_attempt_us == 0 ||
                      now_us - s_sd_stats_last_attempt_us >=
                          STORAGE_SD_INFO_RETRY_INTERVAL_US;
    } else {
        refresh_due = s_sd_stats_last_success_us == 0 ||
                      now_us - s_sd_stats_last_success_us >=
                          STORAGE_SD_INFO_REFRESH_INTERVAL_US;
    }
    if (refresh_due) {
        s_sd_stats_last_attempt_us = now_us;
    }
    portEXIT_CRITICAL(&s_sd_stats_mux);

    if (refresh_due) {
        esp_err_t refresh_error =
            storage_manager_sd_io_lock(0);
        if (refresh_error == ESP_OK) {
            uint64_t refreshed_total_bytes = 0U;
            uint64_t refreshed_free_bytes = 0U;
            if (sd_card_is_mounted()) {
                refresh_error = esp_vfs_fat_info(
                    STORAGE_MANAGER_SD_MOUNT_POINT,
                    &refreshed_total_bytes, &refreshed_free_bytes);
            } else {
                refresh_error = ESP_ERR_INVALID_STATE;
            }

            /*
             * Publish the result before releasing the SD mutex. Otherwise a
             * filesystem mutation could run after the FATFS query, invalidate
             * the cache, and then be overwritten by this older query result.
             */
            if (refresh_error == ESP_OK && refreshed_total_bytes > 0U &&
                refreshed_free_bytes <= refreshed_total_bytes) {
                portENTER_CRITICAL(&s_sd_stats_mux);
                s_sd_cached_total_bytes = refreshed_total_bytes;
                s_sd_cached_free_bytes = refreshed_free_bytes;
                s_sd_stats_cache_valid = true;
                s_sd_stats_dirty = false;
                s_sd_stats_last_success_us = now_us;
                portEXIT_CRITICAL(&s_sd_stats_mux);
            } else {
                portENTER_CRITICAL(&s_sd_stats_mux);
                s_sd_stats_dirty = true;
                portEXIT_CRITICAL(&s_sd_stats_mux);
            }
            storage_manager_sd_io_unlock();

            if (refresh_error != ESP_OK || refreshed_total_bytes == 0U ||
                refreshed_free_bytes > refreshed_total_bytes) {
                ESP_LOGD(TAG, "SD capacity refresh did not complete: %s",
                         esp_err_to_name(refresh_error == ESP_OK
                                             ? ESP_ERR_INVALID_SIZE
                                             : refresh_error));
            }
        } else {
            portENTER_CRITICAL(&s_sd_stats_mux);
            s_sd_stats_dirty = true;
            portEXIT_CRITICAL(&s_sd_stats_mux);
        }
    }

    portENTER_CRITICAL(&s_sd_stats_mux);
    *total_bytes = s_sd_cached_total_bytes;
    *free_bytes = s_sd_cached_free_bytes;
    *valid = s_sd_stats_cache_valid;
    portEXIT_CRITICAL(&s_sd_stats_mux);
    return *valid ? ESP_OK : ESP_ERR_NOT_FOUND;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
static bool relative_path_is_safe(const char *path)
{
    if (path == NULL || path[0] == '/') {
        return false;
    }

    const size_t length = strlen(path);
    if (length >= STORAGE_MANAGER_SD_PATH_MAX) {
        return false;
    }
    if (length == 0U) {
        return true;
    }

    const char *component = path;
    for (const unsigned char *cursor = (const unsigned char *)path; ; ++cursor) {
        const unsigned char value = *cursor;
        if (value == '\\' || value == ':' || value == '?' || value == '#' ||
            value == '*' || value == '"' || value == '<' || value == '>' ||
            value == '|' || (value != '\0' && value < 0x20U) ||
            value == 0x7fU) {
            return false;
        }

        if (value == '/' || value == '\0') {
            const size_t component_length =
                (size_t)((const char *)cursor - component);
            if (component_length == 0U ||
                (component_length == 1U && component[0] == '.') ||
                (component_length == 2U && component[0] == '.' &&
                 component[1] == '.')) {
                return false;
            }
            if (value == '\0') {
                break;
            }
            component = (const char *)cursor + 1;
        }
    }
    return true;
}
#endif

static int entry_compare(const void *left, const void *right)
{
    const storage_manager_entry_t *a = (const storage_manager_entry_t *)left;
    const storage_manager_entry_t *b = (const storage_manager_entry_t *)right;
    const bool a_group = a->type == STORAGE_ENTRY_SD_DIRECTORY ||
                         a->type == STORAGE_ENTRY_FLASH_DIRECTORY ||
                         a->type == STORAGE_ENTRY_NVS_NAMESPACE;
    const bool b_group = b->type == STORAGE_ENTRY_SD_DIRECTORY ||
                         b->type == STORAGE_ENTRY_FLASH_DIRECTORY ||
                         b->type == STORAGE_ENTRY_NVS_NAMESPACE;
    if (a_group != b_group) {
        return a_group ? -1 : 1;
    }
    return strcasecmp(a->name, b->name);
}

bool storage_manager_sd_is_enabled(void)
{
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    return true;
#else
    return false;
#endif
}

bool storage_manager_sd_is_mounted(void)
{
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    return sd_card_is_mounted();
#else
    return false;
#endif
}

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
static void sd_mount_schedule_retry(bool mount_attempt_failed)
{
    if (mount_attempt_failed) {
        if (s_sd_mount_retry_delay_ms == 0U) {
            s_sd_mount_retry_delay_ms = STORAGE_SD_MOUNT_RETRY_INITIAL_MS;
        } else if (s_sd_mount_retry_delay_ms < STORAGE_SD_MOUNT_RETRY_MAX_MS) {
            const uint32_t doubled = s_sd_mount_retry_delay_ms * 2U;
            s_sd_mount_retry_delay_ms = doubled > STORAGE_SD_MOUNT_RETRY_MAX_MS
                                            ? STORAGE_SD_MOUNT_RETRY_MAX_MS
                                            : doubled;
        }
    } else if (s_sd_mount_retry_delay_ms == 0U) {
        s_sd_mount_retry_delay_ms = STORAGE_SD_MOUNT_RETRY_INITIAL_MS;
    }

    s_sd_mount_retry_at_us = esp_timer_get_time() +
                             ((int64_t)s_sd_mount_retry_delay_ms * 1000LL);
}

static bool sd_mount_has_internal_dma_headroom(void)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
    const uint32_t free_bytes = heap_caps_get_free_size(caps);
    const uint32_t largest_block = heap_caps_get_largest_free_block(caps);
    if (free_bytes >= STORAGE_SD_MOUNT_MIN_INTERNAL_DMA_FREE_BYTES &&
        largest_block >= STORAGE_SD_MOUNT_MIN_INTERNAL_DMA_LARGEST_BYTES) {
        return true;
    }

    const int64_t now_us = esp_timer_get_time();
    if (s_sd_last_memory_defer_log_us == 0 ||
        now_us - s_sd_last_memory_defer_log_us >= STORAGE_SD_MOUNT_DEFER_LOG_INTERVAL_US) {
        ESP_LOGW(TAG,
                 "Deferring SD mount to protect Wi-Fi/internal DMA reserve: "
                 "free=%u largest=%u (required >=%u free, >=%u contiguous)",
                 (unsigned)free_bytes, (unsigned)largest_block,
                 (unsigned)STORAGE_SD_MOUNT_MIN_INTERNAL_DMA_FREE_BYTES,
                 (unsigned)STORAGE_SD_MOUNT_MIN_INTERNAL_DMA_LARGEST_BYTES);
        s_sd_last_memory_defer_log_us = now_us;
    }
    return false;
}
#endif

esp_err_t storage_manager_sd_ensure_mounted(void)
{
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    esp_err_t error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) {
        return error;
    }

    if (sd_card_is_mounted()) {
        s_sd_mount_retry_at_us = 0;
        s_sd_mount_retry_delay_ms = 0U;
        s_sd_last_memory_defer_log_us = 0;
        storage_manager_sd_io_unlock();
        return ESP_OK;
    }
#if SIBOS_CFG_STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT
    if (s_sd_early_mount_attempted) {
        error = s_sd_early_mount_result;
        storage_manager_sd_io_unlock();
        return error;
    }
#endif

    const int64_t now_us = esp_timer_get_time();
    if (s_sd_mount_retry_at_us > now_us) {
        storage_manager_sd_io_unlock();
        return ESP_ERR_TIMEOUT;
    }

    /* Do not begin SPI3/card probing while Wi-Fi has too little internal DMA RAM. */
    if (!sd_mount_has_internal_dma_headroom()) {
        sd_mount_schedule_retry(false);
        storage_manager_sd_io_unlock();
        return ESP_ERR_NO_MEM;
    }

    /* Never auto-format inserted media: preserve existing card contents. */
    error = sd_card_mount(STORAGE_MANAGER_SD_MOUNT_POINT, false);
    if (error != ESP_OK && sd_card_is_mounted()) {
        /* A mount completed while another caller was waiting for the mutex. */
        error = ESP_OK;
    }
    if (error == ESP_OK) {
        s_sd_mount_retry_at_us = 0;
        s_sd_mount_retry_delay_ms = 0U;
        s_sd_last_memory_defer_log_us = 0;
        storage_manager_sd_stats_invalidate();
        ESP_LOGI(TAG, "SD card mounted successfully after internal-DMA headroom check");
    } else {
        sd_mount_schedule_retry(true);
        ESP_LOGW(TAG, "SD-card mount failed: %s; retry in %lu ms",
                 esp_err_to_name(error), (unsigned long)s_sd_mount_retry_delay_ms);
    }
    storage_manager_sd_io_unlock();
    return error;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t storage_manager_sd_early_mount(void)
{
#if SIBOS_CFG_STORAGE_DIAGNOSTIC_SD_EARLY_MOUNT
    esp_err_t error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) {
        return error;
    }
    if (s_sd_early_mount_attempted) {
        error = s_sd_early_mount_result;
        storage_manager_sd_io_unlock();
        return error;
    }

    /* Mark before touching the hardware so no later caller can retry it. */
    s_sd_early_mount_attempted = true;
    ESP_LOGI(TAG,
             "SD early-mount diagnostic: attempting one mount before "
             "Wi-Fi/HTTP/LVGL/device-monitor startup");
    s_sd_early_mount_result =
        sd_card_mount(STORAGE_MANAGER_SD_MOUNT_POINT, false);
    if (s_sd_early_mount_result == ESP_OK) {
        storage_manager_sd_stats_invalidate();
        ESP_LOGI(TAG, "SD early-mount diagnostic: card mounted successfully");
    } else {
        ESP_LOGW(TAG,
                 "SD early-mount diagnostic: first mount failed (%s); "
                 "later File Manager refreshes will not retry",
                 esp_err_to_name(s_sd_early_mount_result));
    }
    error = s_sd_early_mount_result;
    storage_manager_sd_io_unlock();
    return error;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t storage_manager_sd_list(const char *relative_path,
                                  storage_manager_entry_t *entries,
                                  size_t capacity,
                                  size_t *count,
                                  bool *truncated)
{
    if (count == NULL || (capacity > 0U && entries == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    *count = 0U;
    if (truncated != NULL) {
        *truncated = false;
    }

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (!relative_path_is_safe(relative_path)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t error = storage_manager_sd_ensure_mounted();
    if (error != ESP_OK) {
        return error;
    }

    char directory_path[STORAGE_MANAGER_SD_PATH_MAX + 16U] = {0};
    const int path_length = snprintf(
        directory_path, sizeof(directory_path), "%s%s%s",
        STORAGE_MANAGER_SD_MOUNT_POINT,
        relative_path[0] == '\0' ? "" : "/",
        relative_path);
    if (path_length < 0 || (size_t)path_length >= sizeof(directory_path)) {
        return ESP_ERR_INVALID_SIZE;
    }

    error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) {
        return error;
    }
    errno = 0;
    DIR *directory = opendir(directory_path);
    if (directory == NULL) {
        const int open_errno = errno;
        ESP_LOGE(TAG, "SD list: opendir failed path='%s' errno=%d (%s)",
                 directory_path, open_errno, strerror(open_errno));
        storage_manager_sd_io_unlock();
        return ESP_ERR_NOT_FOUND;
    }

    size_t raw_entries = 0U;
    size_t stat_failures = 0U;
    size_t path_failures = 0U;
    int readdir_errno = 0;
    while (true) {
        errno = 0;
        struct dirent *item = readdir(directory);
        if (item == NULL) {
            readdir_errno = errno;
            break;
        }
        raw_entries++;
        if (strcmp(item->d_name, ".") == 0 ||
            strcmp(item->d_name, "..") == 0) {
            continue;
        }
        if (*count >= capacity) {
            if (truncated != NULL) {
                *truncated = true;
            }
            break;
        }

        char full_path[STORAGE_MANAGER_SD_PATH_MAX +
                       STORAGE_MANAGER_ENTRY_NAME_MAX + 20U] = {0};
        const int full_length = snprintf(full_path, sizeof(full_path),
                                         "%s/%s", directory_path, item->d_name);
        if (full_length < 0 || (size_t)full_length >= sizeof(full_path)) {
            path_failures++;
            continue;
        }

        struct stat info = {0};
        if (stat(full_path, &info) != 0) {
            stat_failures++;
            ESP_LOGW(TAG, "SD list: stat failed entry='%s' errno=%d (%s)",
                     full_path, errno, strerror(errno));
            continue;
        }

        storage_manager_entry_t *entry = &entries[*count];
        memset(entry, 0, sizeof(*entry));
        (void)strlcpy(entry->name, item->d_name, sizeof(entry->name));
        entry->type = S_ISDIR(info.st_mode)
                          ? STORAGE_ENTRY_SD_DIRECTORY
                          : STORAGE_ENTRY_SD_FILE;
        entry->size_bytes = S_ISDIR(info.st_mode)
                                ? 0U : (uint64_t)info.st_size;
        (*count)++;
    }

    closedir(directory);
    storage_manager_sd_io_unlock();
    ESP_LOGI(TAG,
             "SD list: path='%s' raw=%u accepted=%u stat_fail=%u path_fail=%u readdir_errno=%d truncated=%d",
             directory_path, (unsigned)raw_entries, (unsigned)*count,
             (unsigned)stat_failures, (unsigned)path_failures,
             readdir_errno, truncated != NULL && *truncated);
    if (*count > 1U) {
        qsort(entries, *count, sizeof(entries[0]), entry_compare);
    }
    return ESP_OK;
#else
    (void)relative_path;
    (void)entries;
    (void)capacity;
    (void)truncated;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t storage_manager_sd_read_preview(const char *relative_path,
                                          char *preview,
                                          size_t preview_size,
                                          uint64_t *file_size)
{
    if (preview == NULL || preview_size < 2U || file_size == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    preview[0] = '\0';
    *file_size = 0U;

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (!relative_path_is_safe(relative_path) || relative_path[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t error = storage_manager_sd_ensure_mounted();
    if (error != ESP_OK) {
        return error;
    }

    char full_path[STORAGE_MANAGER_SD_PATH_MAX + 16U] = {0};
    const int path_length = snprintf(full_path, sizeof(full_path),
                                     "%s/%s", STORAGE_MANAGER_SD_MOUNT_POINT,
                                     relative_path);
    if (path_length < 0 || (size_t)path_length >= sizeof(full_path)) {
        return ESP_ERR_INVALID_SIZE;
    }

    error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) {
        return error;
    }
    struct stat info = {0};
    if (stat(full_path, &info) != 0 || S_ISDIR(info.st_mode)) {
        storage_manager_sd_io_unlock();
        return ESP_ERR_NOT_FOUND;
    }
    *file_size = (uint64_t)info.st_size;
    if (*file_size > STORAGE_MANAGER_SD_PREVIEW_MAX_FILE_BYTES) {
        ESP_LOGW(TAG,
                 "SD preview refused for oversized file (%llu bytes; limit=%llu)",
                 (unsigned long long)*file_size,
                 (unsigned long long)STORAGE_MANAGER_SD_PREVIEW_MAX_FILE_BYTES);
        storage_manager_sd_io_unlock();
        return ESP_ERR_INVALID_SIZE;
    }

    FILE *file = fopen(full_path, "rb");
    if (file == NULL) {
        storage_manager_sd_io_unlock();
        return ESP_FAIL;
    }

    const size_t bytes_read = fread(preview, 1U, preview_size - 1U, file);
    const bool read_failed = ferror(file) != 0;
    const int close_result = fclose(file);
    storage_manager_sd_io_unlock();
    if (read_failed || close_result != 0) {
        preview[0] = '\0';
        return ESP_FAIL;
    }

    bool text_file = true;
    for (size_t index = 0; index < bytes_read; ++index) {
        const unsigned char value = (unsigned char)preview[index];
        if (value == 0U ||
            (value < 0x20U && value != '\n' && value != '\r' && value != '\t') ||
            value == 0x7fU) {
            text_file = false;
            break;
        }
    }

    if (!text_file) {
        (void)snprintf(preview, preview_size,
                       "Binary file (%llu bytes); preview not shown.",
                       (unsigned long long)*file_size);
        return ESP_OK;
    }

    preview[bytes_read] = '\0';
    if ((uint64_t)bytes_read < *file_size && bytes_read + 4U < preview_size) {
        (void)strlcat(preview, "\n...", preview_size);
    }
    return ESP_OK;
#else
    (void)relative_path;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t storage_manager_sd_ensure_directory(const char *relative_path)
{
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (!relative_path_is_safe(relative_path) || relative_path[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t error = storage_manager_sd_ensure_mounted();
    if (error != ESP_OK) return error;

    char relative_copy[STORAGE_MANAGER_SD_PATH_MAX];
    if (strlcpy(relative_copy, relative_path, sizeof(relative_copy)) >=
        sizeof(relative_copy)) return ESP_ERR_INVALID_SIZE;

    char current_path[STORAGE_MANAGER_SD_PATH_MAX + 16U];
    const int root_length = snprintf(current_path, sizeof(current_path), "%s",
                                     STORAGE_MANAGER_SD_MOUNT_POINT);
    if (root_length < 0 || (size_t)root_length >= sizeof(current_path)) {
        return ESP_ERR_INVALID_SIZE;
    }

    error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return error;

    bool created_directory = false;
    char *component = relative_copy;
    while (component != NULL) {
        char *slash = strchr(component, '/');
        if (slash != NULL) *slash = '\0';
        const size_t used = strlen(current_path);
        const int appended = snprintf(current_path + used,
                                       sizeof(current_path) - used,
                                       "/%s", component);
        if (appended < 0 || (size_t)appended >= sizeof(current_path) - used) {
            error = ESP_ERR_INVALID_SIZE;
            break;
        }

        if (mkdir(current_path, 0775) != 0) {
            if (errno != EEXIST) {
                error = ESP_FAIL;
                break;
            }
            struct stat info = {0};
            if (stat(current_path, &info) != 0 || !S_ISDIR(info.st_mode)) {
                error = ESP_ERR_INVALID_STATE;
                break;
            }
        } else {
            created_directory = true;
        }
        component = (slash != NULL) ? slash + 1 : NULL;
    }
    storage_manager_sd_io_unlock();
    if (error == ESP_OK && created_directory) {
        storage_manager_sd_stats_invalidate();
    }
    return error;
#else
    (void)relative_path;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t storage_manager_sd_append_file_open(const char *relative_path,
                                               const char *header,
                                               storage_manager_sd_append_file_t *file)
{
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (file == NULL || file->stream != NULL ||
        !relative_path_is_safe(relative_path) || relative_path[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t error = storage_manager_sd_ensure_mounted();
    if (error != ESP_OK) return error;

    char full_path[STORAGE_MANAGER_SD_PATH_MAX + 16U] = {0};
    const int path_length = snprintf(full_path, sizeof(full_path), "%s/%s",
                                     STORAGE_MANAGER_SD_MOUNT_POINT,
                                     relative_path);
    if (path_length < 0 || (size_t)path_length >= sizeof(full_path)) {
        return ESP_ERR_INVALID_SIZE;
    }

    error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return error;

    FILE *stream = NULL;
    struct stat info = {0};
    bool write_header = false;
    if (error == ESP_OK) {
        /* Use fstat on the opened handle; path stat can misreport existing FatFS files. */
        stream = fopen(full_path, "ab+");
        if (stream == NULL) {
            error = ESP_FAIL;
        } else if (fstat(fileno(stream), &info) != 0) {
            error = ESP_FAIL;
        } else if (S_ISDIR(info.st_mode)) {
            error = ESP_ERR_INVALID_STATE;
        } else {
            write_header = info.st_size == 0;
            ESP_LOGI(TAG, "SD append file ready: %s size=%lld header=%s",
                     relative_path, (long long)info.st_size,
                     write_header ? "created" : "existing");
        }
    }
    if (error == ESP_OK && write_header && header != NULL && header[0] != '\0') {
        const size_t header_length = strlen(header);
        if (fwrite(header, 1U, header_length, stream) != header_length ||
            fflush(stream) != 0 || fsync(fileno(stream)) != 0) {
            error = ESP_FAIL;
        }
    }
    if (error != ESP_OK && stream != NULL) {
        (void)fclose(stream);
        stream = NULL;
    }
    if (error == ESP_OK) {
        file->stream = stream;
        ESP_LOGI(TAG, "SD append session opened: %s header=%s",
                 relative_path, write_header ? "created" : "existing");
    }
    storage_manager_sd_io_unlock();
    if (error == ESP_OK && write_header) storage_manager_sd_stats_invalidate();
    return error;
#else
    (void)relative_path;
    (void)header;
    (void)file;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t storage_manager_sd_append_file_write(storage_manager_sd_append_file_t *file,
                                                const char *text,
                                                size_t text_length,
                                                size_t *written_bytes)
{
    if (written_bytes != NULL) *written_bytes = 0U;
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (file == NULL || file->stream == NULL ||
        (text == NULL && text_length != 0U)) return ESP_ERR_INVALID_ARG;
    esp_err_t error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return error;
    FILE *stream = (FILE *)file->stream;
    const size_t written = text_length > 0U ? fwrite(text, 1U, text_length, stream) : 0U;
    const int flush_result = fflush(stream);
    const int sync_result = flush_result == 0 ? fsync(fileno(stream)) : -1;
    if (written_bytes != NULL) *written_bytes = written;
    if (written != text_length || flush_result != 0 || sync_result != 0) {
        clearerr(stream);
        error = ESP_FAIL;
    }
    storage_manager_sd_io_unlock();
    return error;
#else
    (void)file; (void)text; (void)text_length; (void)written_bytes;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t storage_manager_sd_append_file_close(storage_manager_sd_append_file_t *file)
{
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (file == NULL) return ESP_ERR_INVALID_ARG;
    if (file->stream == NULL) return ESP_OK;
    esp_err_t error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return error;
    FILE *stream = (FILE *)file->stream;
    file->stream = NULL;
    if (fclose(stream) != 0) error = ESP_FAIL;
    storage_manager_sd_io_unlock();
    return error;
#else
    (void)file;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t storage_manager_sd_append_text(const char *relative_path,
                                         const char *header,
                                         const char *text,
                                         size_t text_length,
                                         size_t *written_bytes)
{
    if (written_bytes != NULL) *written_bytes = 0U;
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (!relative_path_is_safe(relative_path) || relative_path[0] == '\0' ||
        text == NULL || (header == NULL && text_length == 0U)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t error = storage_manager_sd_ensure_mounted();
    if (error != ESP_OK) return error;

    char full_path[STORAGE_MANAGER_SD_PATH_MAX + 16U] = {0};
    const int path_length = snprintf(full_path, sizeof(full_path), "%s/%s",
                                     STORAGE_MANAGER_SD_MOUNT_POINT,
                                     relative_path);
    if (path_length < 0 || (size_t)path_length >= sizeof(full_path)) {
        return ESP_ERR_INVALID_SIZE;
    }

    const int64_t append_started_us = esp_timer_get_time();
    int64_t lock_wait_us = 0;
    int64_t stat_us = 0;
    int64_t open_us = 0;
    int64_t fdopen_us = 0;
    int64_t write_us = 0;
    int64_t flush_us = 0;
    int64_t close_us = 0;

    int64_t stage_started_us = esp_timer_get_time();
    error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    lock_wait_us = esp_timer_get_time() - stage_started_us;
    if (error != ESP_OK) {
        ESP_LOGW(TAG,
                 "SD append timing: %s lock=%lld us result=%s",
                 relative_path, (long long)lock_wait_us,
                 esp_err_to_name(error));
        return error;
    }

    struct stat info = {0};
    bool write_header = false;
    stage_started_us = esp_timer_get_time();
    const int stat_result = stat(full_path, &info);
    const int stat_errno = errno;
    stat_us = esp_timer_get_time() - stage_started_us;
    if (stat_result == 0) {
        if (S_ISDIR(info.st_mode)) {
            storage_manager_sd_io_unlock();
            ESP_LOGW(TAG,
                     "SD append timing: %s lock=%lld us stat=%lld us "
                     "result=%s",
                     relative_path, (long long)lock_wait_us,
                     (long long)stat_us,
                     esp_err_to_name(ESP_ERR_INVALID_STATE));
            return ESP_ERR_INVALID_STATE;
        }
        write_header = info.st_size == 0;
    } else if (stat_errno == ENOENT) {
        write_header = true;
    } else {
        storage_manager_sd_io_unlock();
        ESP_LOGW(TAG,
                 "SD append timing: %s lock=%lld us stat=%lld us result=ESP_FAIL errno=%d",
                 relative_path, (long long)lock_wait_us,
                 (long long)stat_us, stat_errno);
        return ESP_FAIL;
    }

    /*
     * Split the former fopen("ab") call into its POSIX VFS open and newlib
     * FILE-stream setup. O_WRONLY|O_CREAT|O_APPEND matches the flags used by
     * fopen("ab"); fdopen() then wraps the already-open descriptor.
     */
    stage_started_us = esp_timer_get_time();
    const int file_descriptor =
        open(full_path, O_WRONLY | O_CREAT | O_APPEND, 0666);
    const int open_errno = errno;
    open_us = esp_timer_get_time() - stage_started_us;
    if (file_descriptor < 0) {
        storage_manager_sd_io_unlock();
        ESP_LOGW(TAG,
                 "SD append timing: %s lock=%lld us stat=%lld us "
                 "open=%lld us result=ESP_FAIL errno=%d",
                 relative_path, (long long)lock_wait_us,
                 (long long)stat_us, (long long)open_us, open_errno);
        return ESP_FAIL;
    }

    stage_started_us = esp_timer_get_time();
    FILE *file = fdopen(file_descriptor, "ab");
    const int fdopen_errno = errno;
    fdopen_us = esp_timer_get_time() - stage_started_us;
    if (file == NULL) {
        (void)close(file_descriptor);
        storage_manager_sd_io_unlock();
        ESP_LOGW(TAG,
                 "SD append timing: %s lock=%lld us stat=%lld us "
                 "open=%lld us fdopen=%lld us result=ESP_FAIL errno=%d",
                 relative_path, (long long)lock_wait_us,
                 (long long)stat_us, (long long)open_us,
                 (long long)fdopen_us, fdopen_errno);
        return ESP_FAIL;
    }

    size_t total_written = 0U;
    bool failed = false;
    stage_started_us = esp_timer_get_time();
    if (write_header && header != NULL && header[0] != '\0') {
        const size_t header_length = strlen(header);
        if (fwrite(header, 1U, header_length, file) != header_length) {
            failed = true;
        } else {
            total_written += header_length;
        }
    }
    if (!failed && text_length > 0U) {
        const size_t actual = fwrite(text, 1U, text_length, file);
        total_written += actual;
        if (actual != text_length) failed = true;
    }
    write_us = esp_timer_get_time() - stage_started_us;

    stage_started_us = esp_timer_get_time();
    if (fflush(file) != 0) failed = true;
    flush_us = esp_timer_get_time() - stage_started_us;

    stage_started_us = esp_timer_get_time();
    if (fclose(file) != 0) failed = true;
    close_us = esp_timer_get_time() - stage_started_us;
    storage_manager_sd_io_unlock();

    const esp_err_t append_result = failed ? ESP_FAIL : ESP_OK;
    const int64_t append_elapsed_us = esp_timer_get_time() - append_started_us;
    ESP_LOGI(TAG,
             "SD append timing: %s lock=%lld us stat=%lld us open=%lld us "
             "fdopen=%lld us write=%lld us flush=%lld us close=%lld us "
             "total=%lld us "
             "bytes=%u result=%s",
             relative_path,
             (long long)lock_wait_us, (long long)stat_us,
             (long long)open_us, (long long)fdopen_us,
             (long long)write_us, (long long)flush_us,
             (long long)close_us,
             (long long)append_elapsed_us, (unsigned)total_written,
             esp_err_to_name(append_result));

    if (written_bytes != NULL) *written_bytes = total_written;
    return append_result;
#else
    (void)relative_path;
    (void)header;
    (void)text;
    (void)text_length;
    (void)written_bytes;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static bool flash_relative_path_is_safe(const char *path)
{
    if (path == NULL || path[0] == '/') return false;
    const size_t length = strlen(path);
    if (length >= STORAGE_MANAGER_FLASH_PATH_MAX) return false;
    if (length == 0U) return true;

    const char *component = path;
    for (const unsigned char *cursor = (const unsigned char *)path; ; ++cursor) {
        const unsigned char value = *cursor;
        if (value == '\\' || value == ':' || value == '?' || value == '#' ||
            value == '*' || value == '"' || value == '<' || value == '>' ||
            value == '|' || (value != '\0' && value < 0x20U) || value == 0x7fU) {
            return false;
        }
        if (value == '/' || value == '\0') {
            const size_t component_length =
                (size_t)((const char *)cursor - component);
            if (component_length == 0U ||
                (component_length == 1U && component[0] == '.') ||
                (component_length == 2U && component[0] == '.' && component[1] == '.')) {
                return false;
            }
            if (value == '\0') break;
            component = (const char *)cursor + 1;
        }
    }
    return true;
}

esp_err_t storage_manager_flash_list(const char *relative_path,
                                     storage_manager_entry_t *entries,
                                     size_t capacity,
                                     size_t *count,
                                     bool *truncated)
{
    if (count == NULL || (capacity > 0U && entries == NULL)) return ESP_ERR_INVALID_ARG;
    *count = 0U;
    if (truncated != NULL) *truncated = false;
    if (!flash_relative_path_is_safe(relative_path)) return ESP_ERR_INVALID_ARG;
    if (!storage_manager_flash_is_mounted()) return ESP_ERR_INVALID_STATE;

    char directory_path[STORAGE_MANAGER_FLASH_PATH_MAX + 16U] = {0};
    const int path_length = snprintf(directory_path, sizeof(directory_path),
                                     "%s%s%s", STORAGE_MANAGER_FLASH_MOUNT_POINT,
                                     relative_path[0] == '\0' ? "" : "/", relative_path);
    if (path_length < 0 || (size_t)path_length >= sizeof(directory_path)) {
        return ESP_ERR_INVALID_SIZE;
    }
    esp_err_t error = storage_manager_flash_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return error;

    DIR *directory = opendir(directory_path);
    if (directory == NULL) {
        storage_manager_flash_io_unlock();
        return ESP_ERR_NOT_FOUND;
    }
    while (true) {
        struct dirent *item = readdir(directory);
        if (item == NULL) break;
        if (strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0) continue;
        if (*count >= capacity) {
            if (truncated != NULL) *truncated = true;
            break;
        }
        char full_path[STORAGE_MANAGER_FLASH_PATH_MAX + STORAGE_MANAGER_ENTRY_NAME_MAX + 20U] = {0};
        const int full_length = snprintf(full_path, sizeof(full_path), "%s/%s",
                                         directory_path, item->d_name);
        if (full_length < 0 || (size_t)full_length >= sizeof(full_path)) continue;
        struct stat info = {0};
        if (stat(full_path, &info) != 0) continue;

        storage_manager_entry_t *entry = &entries[*count];
        memset(entry, 0, sizeof(*entry));
        (void)strlcpy(entry->name, item->d_name, sizeof(entry->name));
        entry->type = S_ISDIR(info.st_mode) ? STORAGE_ENTRY_FLASH_DIRECTORY
                                            : STORAGE_ENTRY_FLASH_FILE;
        entry->size_bytes = S_ISDIR(info.st_mode) ? 0U : (uint64_t)info.st_size;
        (*count)++;
    }
    closedir(directory);
    storage_manager_flash_io_unlock();
    if (*count > 1U) qsort(entries, *count, sizeof(entries[0]), entry_compare);
    return ESP_OK;
}

esp_err_t storage_manager_flash_read_preview(const char *relative_path,
                                              char *preview,
                                              size_t preview_size,
                                              uint64_t *file_size)
{
    if (preview == NULL || preview_size < 2U || file_size == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    preview[0] = '\0';
    *file_size = 0U;
    if (!flash_relative_path_is_safe(relative_path) || relative_path[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (!storage_manager_flash_is_mounted()) return ESP_ERR_INVALID_STATE;

    char full_path[STORAGE_MANAGER_FLASH_PATH_MAX + 16U] = {0};
    const int path_length = snprintf(full_path, sizeof(full_path), "%s/%s",
                                     STORAGE_MANAGER_FLASH_MOUNT_POINT, relative_path);
    if (path_length < 0 || (size_t)path_length >= sizeof(full_path)) return ESP_ERR_INVALID_SIZE;

    esp_err_t error = storage_manager_flash_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return error;
    struct stat info = {0};
    if (stat(full_path, &info) != 0 || !S_ISREG(info.st_mode)) {
        storage_manager_flash_io_unlock();
        return ESP_ERR_NOT_FOUND;
    }
    *file_size = (uint64_t)info.st_size;
    if (*file_size > STORAGE_MANAGER_FLASH_PREVIEW_MAX_FILE_BYTES) {
        storage_manager_flash_io_unlock();
        return ESP_ERR_INVALID_SIZE;
    }
    FILE *file = fopen(full_path, "rb");
    if (file == NULL) {
        storage_manager_flash_io_unlock();
        return ESP_FAIL;
    }
    const size_t bytes_read = fread(preview, 1U, preview_size - 1U, file);
    const bool read_failed = ferror(file) != 0;
    const int close_result = fclose(file);
    storage_manager_flash_io_unlock();
    if (read_failed || close_result != 0) {
        preview[0] = '\0';
        return ESP_FAIL;
    }

    /* Never pass binary bytes through the JSON text-preview endpoint. */
    for (size_t index = 0U; index < bytes_read; ++index) {
        const unsigned char value = (unsigned char)preview[index];
        if (value == 0U ||
            (value < 0x20U && value != '\n' && value != '\r' && value != '\t') ||
            value == 0x7fU) {
            (void)snprintf(preview, preview_size,
                           "Binary file (%llu bytes); preview not shown.",
                           (unsigned long long)*file_size);
            return ESP_OK;
        }
    }

    preview[bytes_read] = '\0';
    if ((uint64_t)bytes_read < *file_size && bytes_read + 4U < preview_size) {
        (void)strlcat(preview, "\n...", preview_size);
    }
    return ESP_OK;
}

esp_err_t storage_manager_nvs_unlock(bool pin_verified)
{
    s_nvs_unlocked = false;
    if (!pin_verified) {
        return ESP_ERR_INVALID_STATE;
    }
    s_nvs_unlocked = true;
    return ESP_OK;
}

void storage_manager_nvs_lock(void)
{
    s_nvs_unlocked = false;
}

bool storage_manager_nvs_is_unlocked(void)
{
    return s_nvs_unlocked;
}

esp_err_t storage_manager_nvs_get_stats(storage_manager_nvs_stats_t *stats)
{
    if (stats == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(stats, 0, sizeof(*stats));
    if (!s_nvs_unlocked) {
        return ESP_ERR_INVALID_STATE;
    }

    nvs_stats_t native_stats = {0};
    const esp_err_t error = nvs_get_stats(STORAGE_MANAGER_NVS_PARTITION,
                                          &native_stats);
    if (error != ESP_OK) {
        return error;
    }

    stats->used_entries = native_stats.used_entries;
    stats->free_entries = native_stats.free_entries;
    stats->available_entries = native_stats.available_entries;
    stats->total_entries = native_stats.total_entries;
    stats->namespace_count = native_stats.namespace_count;
    return ESP_OK;
}

esp_err_t storage_manager_nvs_list_namespaces(storage_manager_entry_t *entries,
                                               size_t capacity,
                                               size_t *count,
                                               bool *truncated)
{
    if (count == NULL || (capacity > 0U && entries == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    *count = 0U;
    if (truncated != NULL) {
        *truncated = false;
    }
    if (!s_nvs_unlocked) {
        return ESP_ERR_INVALID_STATE;
    }

    nvs_iterator_t iterator = NULL;
    esp_err_t error = nvs_entry_find(STORAGE_MANAGER_NVS_PARTITION, NULL,
                                     NVS_TYPE_ANY, &iterator);
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (error != ESP_OK) {
        return error;
    }

    while (iterator != NULL) {
        nvs_entry_info_t info = {0};
        error = nvs_entry_info(iterator, &info);
        if (error != ESP_OK) {
            break;
        }

        bool found = false;
        for (size_t index = 0; index < *count; ++index) {
            if (strcmp(entries[index].name, info.namespace_name) == 0) {
                found = true;
                break;
            }
        }

        if (!found) {
            if (*count >= capacity) {
                if (truncated != NULL) {
                    *truncated = true;
                }
                break;
            }
            storage_manager_entry_t *entry = &entries[*count];
            memset(entry, 0, sizeof(*entry));
            (void)strlcpy(entry->name, info.namespace_name,
                          sizeof(entry->name));
            entry->type = STORAGE_ENTRY_NVS_NAMESPACE;
            (*count)++;
        }

        error = nvs_entry_next(&iterator);
        if (error == ESP_ERR_NVS_NOT_FOUND) {
            error = ESP_OK;
            break;
        }
        if (error != ESP_OK) {
            break;
        }
    }

    nvs_release_iterator(iterator);
    if (error != ESP_OK) {
        return error;
    }
    if (*count > 1U) {
        qsort(entries, *count, sizeof(entries[0]), entry_compare);
    }
    return ESP_OK;
}

const char *storage_manager_nvs_type_name(nvs_type_t type)
{
    switch (type) {
    case NVS_TYPE_U8: return "U8";
    case NVS_TYPE_I8: return "I8";
    case NVS_TYPE_U16: return "U16";
    case NVS_TYPE_I16: return "I16";
    case NVS_TYPE_U32: return "U32";
    case NVS_TYPE_I32: return "I32";
    case NVS_TYPE_U64: return "U64";
    case NVS_TYPE_I64: return "I64";
    case NVS_TYPE_FLOAT: return "FLOAT";
    case NVS_TYPE_DOUBLE: return "DOUBLE";
    case NVS_TYPE_STR: return "STRING";
    case NVS_TYPE_BLOB: return "BLOB";
    default: return "UNKNOWN";
    }
}

static uint64_t nvs_scalar_size(nvs_type_t type)
{
    switch (type) {
    case NVS_TYPE_U8:
    case NVS_TYPE_I8:
        return 1U;
    case NVS_TYPE_U16:
    case NVS_TYPE_I16:
        return 2U;
    case NVS_TYPE_U32:
    case NVS_TYPE_I32:
    case NVS_TYPE_FLOAT:
        return 4U;
    case NVS_TYPE_U64:
    case NVS_TYPE_I64:
    case NVS_TYPE_DOUBLE:
        return 8U;
    default:
        return 0U;
    }
}

esp_err_t storage_manager_nvs_list_keys(const char *namespace_name,
                                        storage_manager_entry_t *entries,
                                        size_t capacity,
                                        size_t *count,
                                        bool *truncated)
{
    if (namespace_name == NULL || namespace_name[0] == '\0' ||
        strlen(namespace_name) >= NVS_NS_NAME_MAX_SIZE ||
        count == NULL || (capacity > 0U && entries == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    *count = 0U;
    if (truncated != NULL) {
        *truncated = false;
    }
    if (!s_nvs_unlocked) {
        return ESP_ERR_INVALID_STATE;
    }

    nvs_iterator_t iterator = NULL;
    esp_err_t error = nvs_entry_find(STORAGE_MANAGER_NVS_PARTITION,
                                     namespace_name, NVS_TYPE_ANY, &iterator);
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (error != ESP_OK) {
        return error;
    }

    while (iterator != NULL) {
        nvs_entry_info_t info = {0};
        error = nvs_entry_info(iterator, &info);
        if (error != ESP_OK) {
            break;
        }

        if (*count >= capacity) {
            if (truncated != NULL) {
                *truncated = true;
            }
            break;
        }

        storage_manager_entry_t *entry = &entries[*count];
        memset(entry, 0, sizeof(*entry));
        (void)strlcpy(entry->name, info.key, sizeof(entry->name));
        entry->type = STORAGE_ENTRY_NVS_KEY;
        entry->nvs_type = info.type;
        entry->size_bytes = nvs_scalar_size(info.type);
        (*count)++;

        error = nvs_entry_next(&iterator);
        if (error == ESP_ERR_NVS_NOT_FOUND) {
            error = ESP_OK;
            break;
        }
        if (error != ESP_OK) {
            break;
        }
    }

    nvs_release_iterator(iterator);
    if (error != ESP_OK) {
        return error;
    }
    if (*count > 1U) {
        qsort(entries, *count, sizeof(entries[0]), entry_compare);
    }
    return ESP_OK;
}

esp_err_t storage_manager_nvs_read_value(const char *namespace_name,
                                         const char *key,
                                         char *value,
                                         size_t value_size,
                                         uint64_t *stored_size,
                                         nvs_type_t *type)
{
    if (namespace_name == NULL || key == NULL || value == NULL ||
        value_size < 2U || stored_size == NULL || type == NULL ||
        namespace_name[0] == '\0' || key[0] == '\0' ||
        strlen(namespace_name) >= NVS_NS_NAME_MAX_SIZE ||
        strlen(key) >= NVS_KEY_NAME_MAX_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }

    value[0] = '\0';
    *stored_size = 0U;
    *type = NVS_TYPE_ANY;
    if (!s_nvs_unlocked) {
        return ESP_ERR_INVALID_STATE;
    }

    nvs_iterator_t iterator = NULL;
    esp_err_t error = nvs_entry_find(STORAGE_MANAGER_NVS_PARTITION,
                                     namespace_name, NVS_TYPE_ANY, &iterator);
    if (error != ESP_OK) {
        return error;
    }

    bool found = false;
    nvs_type_t found_type = NVS_TYPE_ANY;
    while (iterator != NULL) {
        nvs_entry_info_t info = {0};
        error = nvs_entry_info(iterator, &info);
        if (error != ESP_OK) {
            break;
        }
        if (strcmp(info.key, key) == 0) {
            found = true;
            found_type = info.type;
            break;
        }
        error = nvs_entry_next(&iterator);
        if (error == ESP_ERR_NVS_NOT_FOUND) {
            error = ESP_OK;
            break;
        }
        if (error != ESP_OK) {
            break;
        }
    }
    nvs_release_iterator(iterator);
    if (error != ESP_OK) {
        return error;
    }
    if (!found) {
        return ESP_ERR_NVS_NOT_FOUND;
    }

    nvs_handle_t handle = 0;
    error = nvs_open_from_partition(STORAGE_MANAGER_NVS_PARTITION,
                                    namespace_name, NVS_READONLY, &handle);
    if (error != ESP_OK) {
        return error;
    }

    char *string_value = NULL;
    switch (found_type) {
    case NVS_TYPE_U8: {
        uint8_t v = 0U;
        error = nvs_get_u8(handle, key, &v);
        if (error == ESP_OK) {
            *stored_size = sizeof(v);
            (void)snprintf(value, value_size, "%u", (unsigned)v);
        }
        break;
    }
    case NVS_TYPE_I8: {
        int8_t v = 0;
        error = nvs_get_i8(handle, key, &v);
        if (error == ESP_OK) {
            *stored_size = sizeof(v);
            (void)snprintf(value, value_size, "%d", (int)v);
        }
        break;
    }
    case NVS_TYPE_U16: {
        uint16_t v = 0U;
        error = nvs_get_u16(handle, key, &v);
        if (error == ESP_OK) {
            *stored_size = sizeof(v);
            (void)snprintf(value, value_size, "%u", (unsigned)v);
        }
        break;
    }
    case NVS_TYPE_I16: {
        int16_t v = 0;
        error = nvs_get_i16(handle, key, &v);
        if (error == ESP_OK) {
            *stored_size = sizeof(v);
            (void)snprintf(value, value_size, "%d", (int)v);
        }
        break;
    }
    case NVS_TYPE_U32: {
        uint32_t v = 0U;
        error = nvs_get_u32(handle, key, &v);
        if (error == ESP_OK) {
            *stored_size = sizeof(v);
            (void)snprintf(value, value_size, "%lu", (unsigned long)v);
        }
        break;
    }
    case NVS_TYPE_I32: {
        int32_t v = 0;
        error = nvs_get_i32(handle, key, &v);
        if (error == ESP_OK) {
            *stored_size = sizeof(v);
            (void)snprintf(value, value_size, "%ld", (long)v);
        }
        break;
    }
    case NVS_TYPE_U64: {
        uint64_t v = 0U;
        error = nvs_get_u64(handle, key, &v);
        if (error == ESP_OK) {
            *stored_size = sizeof(v);
            (void)snprintf(value, value_size, "%llu",
                           (unsigned long long)v);
        }
        break;
    }
    case NVS_TYPE_I64: {
        int64_t v = 0;
        error = nvs_get_i64(handle, key, &v);
        if (error == ESP_OK) {
            *stored_size = sizeof(v);
            (void)snprintf(value, value_size, "%lld", (long long)v);
        }
        break;
    }
    case NVS_TYPE_FLOAT: {
        float v = 0.0f;
        error = nvs_get_float(handle, key, &v);
        if (error == ESP_OK) {
            *stored_size = sizeof(v);
            (void)snprintf(value, value_size, "%.7g", (double)v);
        }
        break;
    }
    case NVS_TYPE_DOUBLE: {
        double v = 0.0;
        error = nvs_get_double(handle, key, &v);
        if (error == ESP_OK) {
            *stored_size = sizeof(v);
            (void)snprintf(value, value_size, "%.12g", v);
        }
        break;
    }
    case NVS_TYPE_STR: {
        size_t required = 0U;
        error = nvs_get_str(handle, key, NULL, &required);
        if (error == ESP_OK) {
            *stored_size = required > 0U ? required - 1U : 0U;
            if (required > 1024U) {
                (void)snprintf(value, value_size,
                               "String is %llu bytes; preview limit is 1024 bytes.",
                               (unsigned long long)*stored_size);
            } else {
                string_value = (char *)malloc(required);
                if (string_value == NULL) {
                    error = ESP_ERR_NO_MEM;
                } else {
                    error = nvs_get_str(handle, key, string_value, &required);
                    if (error == ESP_OK) {
                        (void)strlcpy(value, string_value, value_size);
                        if (strlen(string_value) >= value_size) {
                            const size_t used = value_size - 1U;
                            if (used > 3U) {
                                memcpy(value + used - 3U, "...", 3U);
                                value[used] = '\0';
                            }
                        }
                    }
                }
            }
        }
        break;
    }
    case NVS_TYPE_BLOB: {
        size_t required = 0U;
        error = nvs_get_blob(handle, key, NULL, &required);
        if (error == ESP_OK) {
            *stored_size = required;
            (void)snprintf(value, value_size,
                           "Binary blob (%llu bytes); contents are not previewed.",
                           (unsigned long long)required);
        }
        break;
    }
    default:
        error = ESP_ERR_NOT_SUPPORTED;
        (void)snprintf(value, value_size, "Unsupported NVS type.");
        break;
    }

    if (string_value != NULL) {
        memset(string_value, 0, strlen(string_value));
        free(string_value);
    }
    nvs_close(handle);
    if (error == ESP_OK) {
        *type = found_type;
    }
    return error;
}
