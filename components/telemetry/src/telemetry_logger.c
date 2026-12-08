#include "telemetry_logger.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "project_config.h"
#include "storage_manager.h"
#include "device_monitor.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"

#define TELEMETRY_QUEUE_DEPTH        24U
#define TELEMETRY_BATCH_SIZE         8U
#define TELEMETRY_BUFFER_BYTES       2048U
#define TELEMETRY_FLUSH_INTERVAL_MS  5000U
#define TELEMETRY_FILE_FLUSH_GAP_MS  750U
#define TELEMETRY_TASK_STACK_BYTES   8192U
#define TELEMETRY_STACK_REPORT_INTERVAL_US (60LL * 1000LL * 1000LL)
#define TELEMETRY_INITIAL_MOUNT_DELAY_MS 20000U
#define TELEMETRY_MOUNT_RETRY_POLL_MS    1000U
#define TELEMETRY_MOUNT_LOG_INTERVAL_US (10LL * 1000LL * 1000LL)
#define TELEMETRY_TASK_PRIORITY      (tskIDLE_PRIORITY + 1U)

#if SIBOS_CFG_STORAGE_TELEMETRY_ENABLE
static const char *TAG = "telemetry_logger";

static QueueHandle_t s_queue;
static TaskHandle_t s_task;
/* Keep queue metadata internal, but place its large snapshot storage in PSRAM. */
static StaticQueue_t s_queue_control;
static uint8_t *s_queue_storage;
static device_data_snapshot_t *s_batch_snapshots;
static char *s_batch_buffers;
static uint32_t s_unsynced_boot_id;
static volatile uint32_t s_dropped_samples;
static uint32_t s_reported_dropped_samples;

static const char *const CSV_HEADERS[3] = {
    "timestamp_local,epoch_ms,uptime_ms,sequence,ina226_status,ina226_valid,ina226_bus_voltage_v,ina226_shunt_voltage_v,ina226_current_a,ina226_power_w,pzem004t_status,pzem004t_responding,pzem004t_valid,pzem004t_voltage_v,pzem004t_current_a,pzem004t_active_power_w,pzem004t_energy_wh,pzem004t_frequency_hz,pzem004t_power_factor,pzem004t_alarm,pzem017_status,pzem017_responding,pzem017_valid,pzem017_voltage_v,pzem017_current_a,pzem017_power_w,pzem017_energy_wh,pzem017_high_voltage_alarm,pzem017_low_voltage_alarm\r\n",
    "timestamp_local,epoch_ms,uptime_ms,sequence,rtc_time_valid,rtc_temperature_valid,rtc_temperature_c,mcu_temperature_valid,mcu_temperature_c,ds18b20_temperature_valid,ds18b20_temperature_c\r\n",
    "timestamp_local,epoch_ms,uptime_ms,sequence,internal_sram_valid,internal_sram_total_bytes,internal_sram_free_bytes,internal_sram_minimum_free_bytes,internal_sram_largest_block_bytes,psram_valid,psram_total_bytes,psram_free_bytes,psram_minimum_free_bytes,psram_largest_block_bytes,nvs_valid,nvs_partition_bytes,nvs_used_entries,nvs_free_entries,nvs_available_entries,nvs_total_entries,nvs_namespace_count,sd_enabled,sd_mounted,sd_valid,sd_total_bytes,sd_free_bytes,core0_stack_valid,core0_stack_total_bytes,core0_stack_minimum_free_bytes,core0_stack_peak_used_bytes,core1_stack_valid,core1_stack_total_bytes,core1_stack_minimum_free_bytes,core1_stack_peak_used_bytes\r\n"
};

typedef struct {
    struct tm calendar;
    bool calendar_valid;
    time_t epoch_seconds;
    char timestamp[32];
    char directory[96];
} telemetry_time_t;

static bool valid_calendar(const struct tm *value)
{
    return value != NULL && value->tm_year >= 120 && value->tm_year <= 250 &&
           value->tm_mon >= 0 && value->tm_mon <= 11 &&
           value->tm_mday >= 1 && value->tm_mday <= 31 &&
           value->tm_hour >= 0 && value->tm_hour <= 23 &&
           value->tm_min >= 0 && value->tm_min <= 59 &&
           value->tm_sec >= 0 && value->tm_sec <= 60;
}

static telemetry_time_t make_time_info(const device_data_snapshot_t *snapshot)
{
    telemetry_time_t result = {0};
    if (snapshot->rtc_time_valid && valid_calendar(&snapshot->date_time)) {
        result.calendar = snapshot->date_time;
        result.calendar_valid = true;
        result.epoch_seconds = mktime(&result.calendar);
    } else {
        const time_t now = time(NULL);
        if (now >= (time_t)1609459200) {
            struct tm local = {0};
            if (localtime_r(&now, &local) != NULL && valid_calendar(&local)) {
                result.calendar = local;
                result.calendar_valid = true;
                result.epoch_seconds = now;
            }
        }
    }

    if (result.calendar_valid) {
        (void)strftime(result.timestamp, sizeof(result.timestamp),
                       "%Y-%m-%dT%H:%M:%S%z", &result.calendar);
        (void)snprintf(result.directory, sizeof(result.directory),
                       "SIBOS/Telemetry/%04d/%02d/%02d",
                       result.calendar.tm_year + 1900,
                       result.calendar.tm_mon + 1,
                       result.calendar.tm_mday);
    } else {
        result.timestamp[0] = '\0';
        (void)snprintf(result.directory, sizeof(result.directory),
                       "SIBOS/Telemetry/unsynced/boot-%08lx",
                       (unsigned long)s_unsynced_boot_id);
    }
    return result;
}

static void float_field(char *output, size_t output_size, bool valid, float value)
{
    if (output_size == 0U) return;
    output[0] = '\0';
    if (valid && isfinite(value)) {
        (void)snprintf(output, output_size, "%.6f", (double)value);
    }
}

static uint64_t epoch_milliseconds(const telemetry_time_t *time_info)
{
    if (!time_info->calendar_valid || time_info->epoch_seconds < 0) return 0U;
    return (uint64_t)time_info->epoch_seconds * 1000ULL;
}

static bool append_text(char *buffer, size_t capacity, size_t *used,
                        const char *text, size_t length)
{
    if (*used > capacity || length > capacity - *used) return false;
    memcpy(buffer + *used, text, length);
    *used += length;
    buffer[*used] = '\0';
    return true;
}

static bool format_electrical_row(const device_data_snapshot_t *snapshot,
                                  const telemetry_time_t *time_info,
                                  char *row, size_t row_size)
{
    char ina_bus[24], ina_shunt[24], ina_current[24], ina_power[24];
    char p004_voltage[24], p004_current[24], p004_power[24];
    char p004_frequency[24], p004_factor[24];
    char p017_voltage[24], p017_current[24], p017_power[24];
    float_field(ina_bus, sizeof(ina_bus), snapshot->ina226_valid, snapshot->ina226.bus_voltage_v);
    float_field(ina_shunt, sizeof(ina_shunt), snapshot->ina226_valid, snapshot->ina226.shunt_voltage_v);
    float_field(ina_current, sizeof(ina_current), snapshot->ina226_valid, snapshot->ina226.current_a);
    float_field(ina_power, sizeof(ina_power), snapshot->ina226_valid, snapshot->ina226.power_w);
    float_field(p004_voltage, sizeof(p004_voltage), snapshot->pzem004t_valid, snapshot->pzem004t.voltage_v);
    float_field(p004_current, sizeof(p004_current), snapshot->pzem004t_valid, snapshot->pzem004t.current_a);
    float_field(p004_power, sizeof(p004_power), snapshot->pzem004t_valid, snapshot->pzem004t.active_power_w);
    float_field(p004_frequency, sizeof(p004_frequency), snapshot->pzem004t_valid, snapshot->pzem004t.frequency_hz);
    float_field(p004_factor, sizeof(p004_factor), snapshot->pzem004t_valid, snapshot->pzem004t.power_factor);
    float_field(p017_voltage, sizeof(p017_voltage), snapshot->pzem017_valid, snapshot->pzem017.voltage_v);
    float_field(p017_current, sizeof(p017_current), snapshot->pzem017_valid, snapshot->pzem017.current_a);
    float_field(p017_power, sizeof(p017_power), snapshot->pzem017_valid, snapshot->pzem017.power_w);

    const int length = snprintf(
        row, row_size,
        "%s,%llu,%llu,%lu,%s,%u,%s,%s,%s,%s,%s,%u,%u,%s,%s,%s,%lu,%s,%s,%u,%s,%u,%u,%s,%s,%s,%lu,%u,%u\r\n",
        time_info->timestamp,
        (unsigned long long)epoch_milliseconds(time_info),
        (unsigned long long)(snapshot->sampled_at_us / 1000ULL),
        (unsigned long)snapshot->sequence,
        device_status_name(snapshot->ina226_status), snapshot->ina226_valid ? 1U : 0U,
        ina_bus, ina_shunt, ina_current, ina_power,
        device_status_name(snapshot->pzem004t_status),
        snapshot->pzem004t_responding ? 1U : 0U,
        snapshot->pzem004t_valid ? 1U : 0U,
        p004_voltage, p004_current, p004_power,
        (unsigned long)snapshot->pzem004t.energy_wh,
        p004_frequency, p004_factor, snapshot->pzem004t.alarm ? 1U : 0U,
        device_status_name(snapshot->pzem017_status),
        snapshot->pzem017_responding ? 1U : 0U,
        snapshot->pzem017_valid ? 1U : 0U,
        p017_voltage, p017_current, p017_power,
        (unsigned long)snapshot->pzem017.energy_wh,
        snapshot->pzem017.high_voltage_alarm ? 1U : 0U,
        snapshot->pzem017.low_voltage_alarm ? 1U : 0U);
    return length > 0 && (size_t)length < row_size;
}

static bool format_environment_row(const device_data_snapshot_t *snapshot,
                                   const telemetry_time_t *time_info,
                                   char *row, size_t row_size)
{
    char rtc_temperature[24], mcu_temperature[24], ds18b20_temperature[24];
    float_field(rtc_temperature, sizeof(rtc_temperature),
                snapshot->rtc_temperature_valid, snapshot->rtc_temperature_c);
    float_field(mcu_temperature, sizeof(mcu_temperature),
                snapshot->mcu_temperature_valid, snapshot->mcu_temperature_c);
    float_field(ds18b20_temperature, sizeof(ds18b20_temperature),
                snapshot->ds18b20_temperature_valid, snapshot->ds18b20_temperature_c);
    const int length = snprintf(
        row, row_size, "%s,%llu,%llu,%lu,%u,%u,%s,%u,%s,%u,%s\r\n",
        time_info->timestamp,
        (unsigned long long)epoch_milliseconds(time_info),
        (unsigned long long)(snapshot->sampled_at_us / 1000ULL),
        (unsigned long)snapshot->sequence,
        snapshot->rtc_time_valid ? 1U : 0U,
        snapshot->rtc_temperature_valid ? 1U : 0U, rtc_temperature,
        snapshot->mcu_temperature_valid ? 1U : 0U, mcu_temperature,
        snapshot->ds18b20_temperature_valid ? 1U : 0U,
        ds18b20_temperature);
    return length > 0 && (size_t)length < row_size;
}

static bool format_system_row(const device_data_snapshot_t *snapshot,
                              const telemetry_time_t *time_info,
                              char *row, size_t row_size)
{
    const sys_mon_snapshot_t *system = &snapshot->system;
    const int length = snprintf(
        row, row_size,
        "%s,%llu,%llu,%lu,%u,%llu,%llu,%llu,%llu,%u,%llu,%llu,%llu,%llu,%u,%llu,%lu,%lu,%lu,%lu,%lu,%u,%u,%u,%llu,%llu,%u,%lu,%lu,%lu,%u,%lu,%lu,%lu\r\n",
        time_info->timestamp,
        (unsigned long long)epoch_milliseconds(time_info),
        (unsigned long long)(snapshot->sampled_at_us / 1000ULL),
        (unsigned long)snapshot->sequence,
        system->internal_sram.valid ? 1U : 0U,
        (unsigned long long)system->internal_sram.total_bytes,
        (unsigned long long)system->internal_sram.free_bytes,
        (unsigned long long)system->internal_sram.minimum_free_bytes,
        (unsigned long long)system->internal_sram.largest_free_block_bytes,
        system->psram.valid ? 1U : 0U,
        (unsigned long long)system->psram.total_bytes,
        (unsigned long long)system->psram.free_bytes,
        (unsigned long long)system->psram.minimum_free_bytes,
        (unsigned long long)system->psram.largest_free_block_bytes,
        system->nvs.valid ? 1U : 0U,
        (unsigned long long)system->nvs.partition_size_bytes,
        (unsigned long)system->nvs.used_entries,
        (unsigned long)system->nvs.free_entries,
        (unsigned long)system->nvs.available_entries,
        (unsigned long)system->nvs.total_entries,
        (unsigned long)system->nvs.namespace_count,
        system->sd.enabled ? 1U : 0U, system->sd.mounted ? 1U : 0U,
        system->sd.valid ? 1U : 0U,
        (unsigned long long)system->sd.total_bytes,
        (unsigned long long)system->sd.free_bytes,
        system->task_stacks.core0_stack.valid ? 1U : 0U,
        (unsigned long)system->task_stacks.core0_stack.total_bytes,
        (unsigned long)system->task_stacks.core0_stack.minimum_free_bytes,
        (unsigned long)system->task_stacks.core0_stack.peak_used_bytes,
        system->task_stacks.core1_stack.valid ? 1U : 0U,
        (unsigned long)system->task_stacks.core1_stack.total_bytes,
        (unsigned long)system->task_stacks.core1_stack.minimum_free_bytes,
        (unsigned long)system->task_stacks.core1_stack.peak_used_bytes);
    return length > 0 && (size_t)length < row_size;
}

static esp_err_t flush_group(const char *directory, char *buffers[3], size_t used[3])
{
    if (directory == NULL || directory[0] == '\0') return ESP_OK;

    ESP_LOGI(TAG, "Telemetry directory preparation start: %s", directory);
    const int64_t directory_started_us = esp_timer_get_time();
    esp_err_t error = storage_manager_sd_ensure_directory(directory);
    const int64_t directory_elapsed_us =
        esp_timer_get_time() - directory_started_us;
    ESP_LOGI(TAG,
             "Telemetry directory preparation done: %lld.%03lld ms (%s)",
             (long long)(directory_elapsed_us / 1000LL),
             (long long)(directory_elapsed_us % 1000LL),
             esp_err_to_name(error));
    if (error != ESP_OK) {
        for (size_t index = 0U; index < 3U; ++index) {
            used[index] = 0U;
            buffers[index][0] = '\0';
        }
        return error;
    }

    static const char *const names[3] = {
        "electrical.csv", "environment.csv", "system.csv"
    };
    esp_err_t first_error = ESP_OK;
    bool first_file = true;
    for (size_t index = 0U; index < 3U; ++index) {
        if (used[index] == 0U) continue;

        /*
         * Spread the three independent FATFS append/sync operations over
         * time instead of issuing them back-to-back every batch interval.
         * The SD mutex is acquired/released inside append_text(), so this
         * delay never holds the card lock and other SD users can run.
         */
        if (!first_file) {
            vTaskDelay(pdMS_TO_TICKS(TELEMETRY_FILE_FLUSH_GAP_MS));
        }
        first_file = false;

        char relative_path[128];
        const int length = snprintf(relative_path, sizeof(relative_path),
                                    "%s/%s", directory, names[index]);
        size_t written = 0U;
        if (length < 0 || (size_t)length >= sizeof(relative_path)) {
            error = ESP_ERR_INVALID_SIZE;
        } else {
            ESP_LOGI(TAG, "CSV append start: %s (data=%u bytes)",
                     names[index], (unsigned)used[index]);
            const int64_t append_started_us = esp_timer_get_time();
            error = storage_manager_sd_append_text(relative_path,
                                                   CSV_HEADERS[index],
                                                   buffers[index], used[index],
                                                   &written);
            const int64_t append_elapsed_us =
                esp_timer_get_time() - append_started_us;
            ESP_LOGI(TAG,
                     "CSV append done: %s duration=%lld.%03lld ms "
                     "data=%u written=%u result=%s",
                     names[index],
                     (long long)(append_elapsed_us / 1000LL),
                     (long long)(append_elapsed_us % 1000LL),
                     (unsigned)used[index], (unsigned)written,
                     esp_err_to_name(error));
        }
        if ((error != ESP_OK || written < used[index]) && first_error == ESP_OK) {
            first_error = error != ESP_OK ? error : ESP_FAIL;
            ESP_LOGE(TAG, "Could not append %s telemetry (%s, %u/%u bytes)",
                     names[index], esp_err_to_name(error),
                     (unsigned)written, (unsigned)used[index]);
        }
        /* Never carry a failed day/session buffer into the next directory. */
        used[index] = 0U;
        buffers[index][0] = '\0';
    }
    if (first_error == ESP_OK) {
        ESP_LOGD(TAG, "Flushed telemetry batch to %s", directory);
    }
    return first_error;
}

static void process_batch(device_data_snapshot_t *batch, size_t batch_count)
{
    if (batch_count == 0U || s_batch_buffers == NULL) return;

    char *buffers[3] = {
        s_batch_buffers,
        s_batch_buffers + TELEMETRY_BUFFER_BYTES,
        s_batch_buffers + (2U * TELEMETRY_BUFFER_BYTES)
    };
    size_t used[3] = {0U, 0U, 0U};
    for (size_t index = 0U; index < 3U; ++index) buffers[index][0] = '\0';

    char active_directory[96] = {0};
    for (size_t sample = 0U; sample < batch_count; ++sample) {
        const telemetry_time_t time_info = make_time_info(&batch[sample]);
        if (active_directory[0] != '\0' &&
            strcmp(active_directory, time_info.directory) != 0) {
            const esp_err_t flush_error = flush_group(active_directory, buffers, used);
            if (flush_error != ESP_OK) {
                ESP_LOGE(TAG, "Telemetry flush failed: %s", esp_err_to_name(flush_error));
            }
        }
        if (active_directory[0] == '\0' ||
            strcmp(active_directory, time_info.directory) != 0) {
            (void)strlcpy(active_directory, time_info.directory,
                          sizeof(active_directory));
        }

        /* Format one category at a time: avoid a 3 x 768-byte stack allocation. */
        char row[768];
        for (size_t category = 0U; category < 3U; ++category) {
            bool valid = false;
            switch (category) {
                case 0U:
                    valid = format_electrical_row(&batch[sample], &time_info,
                                                  row, sizeof(row));
                    break;
                case 1U:
                    valid = format_environment_row(&batch[sample], &time_info,
                                                   row, sizeof(row));
                    break;
                case 2U:
                    valid = format_system_row(&batch[sample], &time_info,
                                              row, sizeof(row));
                    break;
                default:
                    break;
            }
            const size_t length = valid ? strlen(row) : 0U;
            if (length == 0U) {
                ESP_LOGE(TAG, "Telemetry row formatting failed (category=%u, sequence=%lu)",
                         (unsigned)category, (unsigned long)batch[sample].sequence);
                continue;
            }
            if (length >= TELEMETRY_BUFFER_BYTES) continue;
            if (used[category] + length >= TELEMETRY_BUFFER_BYTES) {
                const esp_err_t flush_error = flush_group(active_directory, buffers, used);
                if (flush_error != ESP_OK) {
                    ESP_LOGE(TAG, "Telemetry batch append failed: %s",
                             esp_err_to_name(flush_error));
                }
            }
            (void)append_text(buffers[category], TELEMETRY_BUFFER_BYTES - 1U,
                              &used[category], row, length);
        }
    }

    const esp_err_t flush_error = flush_group(active_directory, buffers, used);
    if (flush_error != ESP_OK) {
        ESP_LOGW(TAG, "Telemetry batch remains unflushed: %s",
                 esp_err_to_name(flush_error));
    }
    const uint32_t dropped = s_dropped_samples;
    if (dropped != s_reported_dropped_samples) {
        ESP_LOGW(TAG, "Telemetry queue has dropped %lu snapshot(s) since startup",
                 (unsigned long)dropped);
        s_reported_dropped_samples = dropped;
    }
}

static void telemetry_writer_task(void *argument)
{
    (void)argument;
    device_data_snapshot_t *const batch = s_batch_snapshots;
    const int64_t startup_mount_deadline_us =
        esp_timer_get_time() + ((int64_t)TELEMETRY_INITIAL_MOUNT_DELAY_MS * 1000LL);
    int64_t last_stack_report_us = esp_timer_get_time();
    int64_t last_mount_log_us = 0;
    int64_t batch_deadline_us = 0;
    size_t pending_count = 0U;

    ESP_LOGI(TAG,
             "SD telemetry writer started (queue=%u in PSRAM, batch=%u in PSRAM, "
             "flush interval=%u ms, initial mount delay=%u ms, stack=%u bytes)",
             TELEMETRY_QUEUE_DEPTH, TELEMETRY_BATCH_SIZE,
             TELEMETRY_FLUSH_INTERVAL_MS, TELEMETRY_INITIAL_MOUNT_DELAY_MS,
             TELEMETRY_TASK_STACK_BYTES);

    while (true) {
        /*
         * Start a batch on the first received sample, then collect until either
         * the five-second flush deadline or the bounded batch capacity is
         * reached. A queue timeout now represents the real flush deadline;
         * it no longer causes a single sample to be written after 250 ms.
         */
        if (pending_count == 0U) {
            if (xQueueReceive(s_queue, &batch[0],
                              pdMS_TO_TICKS(1000U)) == pdTRUE) {
                pending_count = 1U;
                batch_deadline_us = esp_timer_get_time() +
                    ((int64_t)TELEMETRY_FLUSH_INTERVAL_MS * 1000LL);
            }
        } else if (pending_count < TELEMETRY_BATCH_SIZE) {
            const int64_t now_us = esp_timer_get_time();
            const int64_t remaining_us = batch_deadline_us - now_us;
            if (remaining_us > 0) {
                const uint32_t remaining_ms =
                    (uint32_t)((remaining_us + 999LL) / 1000LL);
                TickType_t wait_ticks = pdMS_TO_TICKS(remaining_ms);
                if (wait_ticks == 0U) wait_ticks = 1U;
                if (xQueueReceive(s_queue, &batch[pending_count],
                                  wait_ticks) == pdTRUE) {
                    pending_count++;
                }
            }
        }

        const int64_t now_us = esp_timer_get_time();
        if (pending_count == 0U) {
            if (now_us - last_stack_report_us >=
                TELEMETRY_STACK_REPORT_INTERVAL_US) {
                const UBaseType_t minimum_free_stack =
                    uxTaskGetStackHighWaterMark(NULL);
                ESP_LOGI(TAG, "Writer stack high-water: %u bytes minimum free",
                         (unsigned)minimum_free_stack);
                if (minimum_free_stack < 1024U) {
                    ESP_LOGW(TAG, "Telemetry writer stack margin is low (%u bytes)",
                             (unsigned)minimum_free_stack);
                }
                last_stack_report_us = now_us;
            }
            continue;
        }

        /* Keep collecting until the interval expires or the batch is full. */
        if (pending_count < TELEMETRY_BATCH_SIZE &&
            now_us < batch_deadline_us) {
            continue;
        }

        if (now_us < startup_mount_deadline_us &&
            !storage_manager_sd_is_mounted()) {
            if (now_us - last_stack_report_us >=
                TELEMETRY_STACK_REPORT_INTERVAL_US) {
                const UBaseType_t minimum_free_stack =
                    uxTaskGetStackHighWaterMark(NULL);
                ESP_LOGI(TAG, "Writer stack high-water: %u bytes minimum free",
                         (unsigned)minimum_free_stack);
                if (minimum_free_stack < 1024U) {
                    ESP_LOGW(TAG, "Telemetry writer stack margin is low (%u bytes)",
                             (unsigned)minimum_free_stack);
                }
                last_stack_report_us = now_us;
            }
            vTaskDelay(pdMS_TO_TICKS(250U));
            continue;
        }

        /* Mount failures keep the current batch intact. The storage manager
         * enforces DMA headroom and exponential retry backoff. */
        const esp_err_t mount_error = storage_manager_sd_ensure_mounted();
        if (mount_error != ESP_OK) {
            if (last_mount_log_us == 0 ||
                now_us - last_mount_log_us >= TELEMETRY_MOUNT_LOG_INTERVAL_US) {
                ESP_LOGW(TAG,
                         "Telemetry waiting for SD mount (%s); retaining %u pending sample(s)",
                         esp_err_to_name(mount_error), (unsigned)pending_count);
                last_mount_log_us = now_us;
            }
            vTaskDelay(pdMS_TO_TICKS(TELEMETRY_MOUNT_RETRY_POLL_MS));
            continue;
        }

        process_batch(batch, pending_count);
        pending_count = 0U;
        batch_deadline_us = 0;
        last_mount_log_us = 0;

        if (now_us - last_stack_report_us >= TELEMETRY_STACK_REPORT_INTERVAL_US) {
            const UBaseType_t minimum_free_stack = uxTaskGetStackHighWaterMark(NULL);
            ESP_LOGI(TAG, "Writer stack high-water: %u bytes minimum free",
                     (unsigned)minimum_free_stack);
            if (minimum_free_stack < 1024U) {
                ESP_LOGW(TAG, "Telemetry writer stack margin is low (%u bytes)",
                         (unsigned)minimum_free_stack);
            }
            last_stack_report_us = now_us;
        }
    }
}
#endif /* SIBOS_CFG_STORAGE_TELEMETRY_ENABLE */

esp_err_t telemetry_logger_start(void)
{
#if SIBOS_CFG_STORAGE_TELEMETRY_ENABLE
    if (s_task != NULL) return ESP_ERR_INVALID_STATE;
    if (!storage_manager_sd_is_enabled()) return ESP_ERR_NOT_SUPPORTED;

    const size_t queue_storage_bytes =
        TELEMETRY_QUEUE_DEPTH * sizeof(device_data_snapshot_t);
    s_queue_storage = heap_caps_malloc(
        queue_storage_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_batch_snapshots = heap_caps_calloc(
        TELEMETRY_BATCH_SIZE, sizeof(device_data_snapshot_t),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_batch_buffers = heap_caps_malloc(
        3U * TELEMETRY_BUFFER_BYTES,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_queue_storage == NULL || s_batch_snapshots == NULL ||
        s_batch_buffers == NULL) {
        if (s_queue_storage != NULL) heap_caps_free(s_queue_storage);
        if (s_batch_snapshots != NULL) heap_caps_free(s_batch_snapshots);
        if (s_batch_buffers != NULL) heap_caps_free(s_batch_buffers);
        s_queue_storage = NULL;
        s_batch_snapshots = NULL;
        s_batch_buffers = NULL;
        return ESP_ERR_NO_MEM;
    }

    /* xQueueCreateStatic keeps its control structure in internal BSS while
     * the supplied queue payload storage resides in PSRAM. */
    s_queue = xQueueCreateStatic(
        TELEMETRY_QUEUE_DEPTH, sizeof(device_data_snapshot_t),
        s_queue_storage, &s_queue_control);
    if (s_queue == NULL) {
        heap_caps_free(s_queue_storage);
        heap_caps_free(s_batch_snapshots);
        heap_caps_free(s_batch_buffers);
        s_queue_storage = NULL;
        s_batch_snapshots = NULL;
        s_batch_buffers = NULL;
        return ESP_ERR_NO_MEM;
    }

    memset(s_batch_snapshots, 0,
           TELEMETRY_BATCH_SIZE * sizeof(device_data_snapshot_t));
    memset(s_batch_buffers, 0, 3U * TELEMETRY_BUFFER_BYTES);
    s_unsynced_boot_id = esp_random();
    s_dropped_samples = 0U;
    s_reported_dropped_samples = 0U;

    /*
     * Experimental: keep only this task's complete execution stack in PSRAM.
     * ESP-IDF keeps the Task Control Block (TCB) in internal RAM, as required
     * by FreeRTOS. The external-stack API requires vTaskDeleteWithCaps().
     */
    const BaseType_t result = xTaskCreatePinnedToCoreWithCaps(
        telemetry_writer_task, "telemetry_writer",
        TELEMETRY_TASK_STACK_BYTES, NULL, TELEMETRY_TASK_PRIORITY,
        &s_task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (result != pdPASS) {
        s_task = NULL;
        vQueueDelete(s_queue);
        s_queue = NULL;
        heap_caps_free(s_queue_storage);
        heap_caps_free(s_batch_snapshots);
        heap_caps_free(s_batch_buffers);
        s_queue_storage = NULL;
        s_batch_snapshots = NULL;
        s_batch_buffers = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t telemetry_logger_submit(const device_data_snapshot_t *snapshot)
{
#if SIBOS_CFG_STORAGE_TELEMETRY_ENABLE
    if (snapshot == NULL) return ESP_ERR_INVALID_ARG;
    if (s_queue == NULL) return ESP_ERR_INVALID_STATE;
    if (xQueueSend(s_queue, snapshot, 0) != pdTRUE) {
        s_dropped_samples++;
        if ((s_dropped_samples & 0x0fU) == 1U) {
            ESP_LOGW(TAG, "Telemetry writer is behind; dropped snapshot sequence %lu",
                     (unsigned long)snapshot->sequence);
        }
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
#else
    (void)snapshot;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

void telemetry_logger_stop(void)
{
#if SIBOS_CFG_STORAGE_TELEMETRY_ENABLE
    if (s_task != NULL) {
        vTaskDeleteWithCaps(s_task);
        s_task = NULL;
    }
    if (s_queue != NULL) {
        vQueueDelete(s_queue);
        s_queue = NULL;
    }
    if (s_queue_storage != NULL) {
        heap_caps_free(s_queue_storage);
        s_queue_storage = NULL;
    }
    if (s_batch_snapshots != NULL) {
        heap_caps_free(s_batch_snapshots);
        s_batch_snapshots = NULL;
    }
    if (s_batch_buffers != NULL) {
        heap_caps_free(s_batch_buffers);
        s_batch_buffers = NULL;
    }
#endif
}
