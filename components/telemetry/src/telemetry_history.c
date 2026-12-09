#include "telemetry_history.h"

#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "project_config.h"
#include "device_data.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "storage_manager.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define TELEMETRY_HISTORY_TAIL_BYTES (32U * 1024U)
#define TELEMETRY_HISTORY_LINE_BYTES 512U

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
#define TELEMETRY_HISTORY_REQUIRED_COLUMNS 29U
#define COLUMN_EPOCH_MS 1U
#define COLUMN_SEQUENCE 3U
#define COLUMN_INA_VALID 5U
#define COLUMN_INA_POWER 9U
#define COLUMN_PZEM004_VALID 12U
#define COLUMN_PZEM004_POWER 15U
#define COLUMN_PZEM017_VALID 22U
#define COLUMN_PZEM017_VOLTAGE 23U
#endif

static const char *TAG = "telemetry_history";
static SemaphoreHandle_t s_history_mutex;
static char s_history_logged_date[TELEMETRY_HISTORY_DATE_LENGTH];
static EXT_RAM_BSS_ATTR telemetry_history_snapshot_t s_history_cache;
static bool s_history_cache_ready;

static bool leap_year(int year)
{
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static bool date_is_valid(const char *date)
{
    if (date == NULL || strlen(date) != 10U ||
        date[4] != '-' || date[7] != '-') return false;

    for (size_t i = 0U; i < 10U; ++i) {
        if (i == 4U || i == 7U) continue;
        if (date[i] < '0' || date[i] > '9') return false;
    }

    const int year = (date[0] - '0') * 1000 +
                     (date[1] - '0') * 100 +
                     (date[2] - '0') * 10 + (date[3] - '0');
    const int month = (date[5] - '0') * 10 + (date[6] - '0');
    const int day = (date[8] - '0') * 10 + (date[9] - '0');
    if (year < 2020 || year > 2250 || month < 1 || month > 12 || day < 1)
        return false;

    static const uint8_t month_days[] =
        {31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U};
    uint8_t maximum = month_days[month - 1];
    if (month == 2 && leap_year(year)) maximum = 29U;
    return day <= maximum;
}

static size_t split_csv_fields(char *line, char **fields, size_t capacity)
{
    if (line == NULL || fields == NULL || capacity == 0U) return 0U;
    size_t count = 1U;
    fields[0] = line;

    for (char *cursor = line; *cursor != '\0'; ++cursor) {
        if (*cursor == '\r' || *cursor == '\n') {
            *cursor = '\0';
            break;
        }
        if (*cursor == ',') {
            *cursor = '\0';
            if (count < capacity) fields[count] = cursor + 1;
            count++;
        }
    }
    return count;
}

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
static bool parse_u32(const char *text, uint32_t *value)
{
    if (text == NULL || text[0] == '\0' || value == NULL) return false;
    errno = 0;
    char *end = NULL;
    const unsigned long parsed = strtoul(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || parsed > UINT32_MAX)
        return false;
    *value = (uint32_t)parsed;
    return true;
}

static bool parse_u64(const char *text, uint64_t *value)
{
    if (text == NULL || text[0] == '\0' || value == NULL) return false;
    errno = 0;
    char *end = NULL;
    const unsigned long long parsed = strtoull(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0') return false;
    *value = (uint64_t)parsed;
    return true;
}

static bool parse_float(const char *text, float *value)
{
    if (text == NULL || text[0] == '\0' || value == NULL) return false;
    errno = 0;
    char *end = NULL;
    const double parsed = strtod(text, &end);
    if (errno != 0 || end == text || *end != '\0' || !isfinite(parsed) ||
        parsed > (double)FLT_MAX || parsed < -(double)FLT_MAX) return false;
    *value = (float)parsed;
    return true;
}

static bool flag_is_true(const char *text)
{
    return text != NULL && text[0] == '1' && text[1] == '\0';
}

static void fill_missing_values(
    telemetry_history_point_t *point,
    telemetry_history_missing_policy_t policy)
{
    if (policy != TELEMETRY_HISTORY_MISSING_ZERO) return;

    if (!point->pzem017_voltage_valid) {
        point->pzem017_voltage_v = 0.0f;
        point->pzem017_voltage_zero_filled = true;
    }
    if (!point->pzem004t_power_valid) {
        point->pzem004t_active_power_w = 0.0f;
        point->pzem004t_power_zero_filled = true;
    }
    if (!point->ina226_power_valid) {
        point->ina226_power_w = 0.0f;
        point->ina226_power_zero_filled = true;
    }
}

static void append_point(telemetry_history_snapshot_t *out,
                         const telemetry_history_point_t *point)
{
    if (out->count == TELEMETRY_HISTORY_MAX_POINTS) {
        memmove(&out->points[0], &out->points[1],
                (TELEMETRY_HISTORY_MAX_POINTS - 1U) *
                    sizeof(out->points[0]));
        out->count--;
        out->truncated = true;
    }
    out->points[out->count++] = *point;
}

static bool parse_row(char *line,
                      telemetry_history_missing_policy_t policy,
                      telemetry_history_point_t *point)
{
    char *fields[TELEMETRY_HISTORY_REQUIRED_COLUMNS] = {0};
    const size_t count = split_csv_fields(
        line, fields, TELEMETRY_HISTORY_REQUIRED_COLUMNS);
    if (count < TELEMETRY_HISTORY_REQUIRED_COLUMNS || point == NULL)
        return false;

    uint32_t sequence = 0U;
    uint64_t epoch_ms = 0U;
    if (!parse_u32(fields[COLUMN_SEQUENCE], &sequence) ||
        !parse_u64(fields[COLUMN_EPOCH_MS], &epoch_ms)) return false;

    memset(point, 0, sizeof(*point));
    point->sequence = sequence;
    point->epoch_ms = epoch_ms;

    point->pzem017_voltage_valid =
        flag_is_true(fields[COLUMN_PZEM017_VALID]) &&
        parse_float(fields[COLUMN_PZEM017_VOLTAGE],
                    &point->pzem017_voltage_v);
    point->pzem004t_power_valid =
        flag_is_true(fields[COLUMN_PZEM004_VALID]) &&
        parse_float(fields[COLUMN_PZEM004_POWER],
                    &point->pzem004t_active_power_w);
    point->ina226_power_valid =
        flag_is_true(fields[COLUMN_INA_VALID]) &&
        parse_float(fields[COLUMN_INA_POWER], &point->ina226_power_w);

    fill_missing_values(point, policy);
    return true;
}

static void append_sequence_gaps(
    telemetry_history_snapshot_t *out,
    const telemetry_history_point_t *previous,
    const telemetry_history_point_t *current,
    telemetry_history_missing_policy_t policy)
{
    if (current->sequence <= previous->sequence + 1U) return;

    const uint32_t missing = current->sequence - previous->sequence - 1U;
    const uint32_t slots = missing > TELEMETRY_HISTORY_MAX_POINTS
                               ? TELEMETRY_HISTORY_MAX_POINTS : missing;
    for (uint32_t index = 0U; index < slots; ++index) {
        const uint32_t sequence = current->sequence - slots + index;
        telemetry_history_point_t point = {0};
        point.sequence = sequence;
        if (current->epoch_ms >= previous->epoch_ms) {
            const uint64_t numerator =
                (uint64_t)(sequence - previous->sequence) *
                (current->epoch_ms - previous->epoch_ms);
            const uint64_t denominator =
                (uint64_t)(current->sequence - previous->sequence);
            point.epoch_ms = previous->epoch_ms + numerator / denominator;
        }
        fill_missing_values(&point, policy);
        append_point(out, &point);
    }
}

static esp_err_t make_csv_path(const char *date, char *path, size_t capacity)
{
    if (!date_is_valid(date) || path == NULL || capacity == 0U)
        return ESP_ERR_INVALID_ARG;

    const int year = (date[0] - '0') * 1000 +
                     (date[1] - '0') * 100 +
                     (date[2] - '0') * 10 + (date[3] - '0');
    const int month = (date[5] - '0') * 10 + (date[6] - '0');
    const int day = (date[8] - '0') * 10 + (date[9] - '0');
    const int length = snprintf(
        path, capacity,
        "SIBOS/Telemetry/%04d/%02d/%02d/electrical.csv",
        year, month, day);
    return length >= 0 && (size_t)length < capacity
               ? ESP_OK : ESP_ERR_INVALID_SIZE;
}
#endif

esp_err_t telemetry_history_read_day(
    const char *date,
    telemetry_history_missing_policy_t missing_policy,
    telemetry_history_snapshot_t *out)
{
    if (out == NULL ||
        (missing_policy != TELEMETRY_HISTORY_MISSING_UNAVAILABLE &&
         missing_policy != TELEMETRY_HISTORY_MISSING_ZERO)) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(out, 0, sizeof(*out));
    if (!date_is_valid(date)) return ESP_ERR_INVALID_ARG;
    (void)strlcpy(out->date, date, sizeof(out->date));

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    esp_err_t error = storage_manager_sd_ensure_mounted();
    if (error != ESP_OK) return error;

    char relative_path[STORAGE_MANAGER_SD_PATH_MAX] = {0};
    error = make_csv_path(date, relative_path, sizeof(relative_path));
    if (error != ESP_OK) return error;

    char full_path[STORAGE_MANAGER_SD_PATH_MAX + 16U] = {0};
    const int path_length = snprintf(
        full_path, sizeof(full_path), "%s/%s",
        STORAGE_MANAGER_SD_MOUNT_POINT, relative_path);
    if (path_length < 0 || (size_t)path_length >= sizeof(full_path))
        return ESP_ERR_INVALID_SIZE;

    error = storage_manager_sd_io_lock(pdMS_TO_TICKS(1500));
    if (error != ESP_OK) return error;

    FILE *file = fopen(full_path, "rb");
    if (file == NULL) {
        const int saved_errno = errno;
        storage_manager_sd_io_unlock();
        return saved_errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }

    char line[TELEMETRY_HISTORY_LINE_BYTES] = {0};
    char *header_fields[TELEMETRY_HISTORY_REQUIRED_COLUMNS] = {0};
    const size_t header_count = fgets(line, sizeof(line), file) != NULL
        ? split_csv_fields(line, header_fields,
                           TELEMETRY_HISTORY_REQUIRED_COLUMNS) : 0U;
    if (header_count < TELEMETRY_HISTORY_REQUIRED_COLUMNS ||
        strcmp(header_fields[COLUMN_EPOCH_MS], "epoch_ms") != 0 ||
        strcmp(header_fields[COLUMN_SEQUENCE], "sequence") != 0 ||
        strcmp(header_fields[COLUMN_INA_VALID], "ina226_valid") != 0 ||
        strcmp(header_fields[COLUMN_INA_POWER], "ina226_power_w") != 0 ||
        strcmp(header_fields[COLUMN_PZEM004_VALID], "pzem004t_valid") != 0 ||
        strcmp(header_fields[COLUMN_PZEM004_POWER], "pzem004t_active_power_w") != 0 ||
        strcmp(header_fields[COLUMN_PZEM017_VALID], "pzem017_valid") != 0 ||
        strcmp(header_fields[COLUMN_PZEM017_VOLTAGE],
               "pzem017_voltage_v") != 0) {
        (void)fclose(file);
        storage_manager_sd_io_unlock();
        return ESP_ERR_INVALID_RESPONSE;
    }

    if (fseek(file, 0L, SEEK_END) != 0) {
        (void)fclose(file);
        storage_manager_sd_io_unlock();
        return ESP_FAIL;
    }
    const long end_offset = ftell(file);
    if (end_offset < 0L) {
        (void)fclose(file);
        storage_manager_sd_io_unlock();
        return ESP_FAIL;
    }

    out->file_available = true;
    const long start_offset = end_offset > (long)TELEMETRY_HISTORY_TAIL_BYTES
        ? end_offset - (long)TELEMETRY_HISTORY_TAIL_BYTES : 0L;
    if (fseek(file, start_offset, SEEK_SET) != 0) {
        (void)fclose(file);
        storage_manager_sd_io_unlock();
        return ESP_FAIL;
    }
    if (start_offset > 0L) {
        if (fgets(line, sizeof(line), file) == NULL && ferror(file)) {
            (void)fclose(file);
            storage_manager_sd_io_unlock();
            return ESP_FAIL;
        }
        const size_t first_length = strlen(line);
        if (first_length > 0U && line[first_length - 1U] != '\n' && !feof(file)) {
            int ch;
            while ((ch = fgetc(file)) != '\n' && ch != EOF) {}
        }
        out->truncated = true;
    }

    telemetry_history_point_t previous = {0};
    bool have_previous = false;
    while (fgets(line, sizeof(line), file) != NULL) {
        const size_t length = strlen(line);
        if (length > 0U && line[length - 1U] != '\n' && !feof(file)) {
            int ch;
            while ((ch = fgetc(file)) != '\n' && ch != EOF) {}
            continue;
        }

        telemetry_history_point_t current = {0};
        if (!parse_row(line, missing_policy, &current)) continue;
        if (have_previous && current.sequence > previous.sequence + 1U)
            append_sequence_gaps(out, &previous, &current, missing_policy);
        append_point(out, &current);
        previous = current;
        have_previous = true;
    }

    const bool read_error = ferror(file) != 0;
    const int close_result = fclose(file);
    storage_manager_sd_io_unlock();
    if (read_error || close_result != 0) return ESP_FAIL;
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static bool get_local_date(char date[TELEMETRY_HISTORY_DATE_LENGTH])
{
    device_data_snapshot_t snapshot = {0};
    if (device_data_get_snapshot(&snapshot, 0) == ESP_OK &&
        snapshot.rtc_time_valid &&
        strftime(date, TELEMETRY_HISTORY_DATE_LENGTH,
                 "%Y-%m-%d", &snapshot.date_time) == 10U &&
        date_is_valid(date)) {
        return true;
    }

    const time_t now = time(NULL);
    struct tm calendar = {0};
    if (now < 0 || localtime_r(&now, &calendar) == NULL) return false;
    return strftime(date, TELEMETRY_HISTORY_DATE_LENGTH,
                    "%Y-%m-%d", &calendar) == 10U && date_is_valid(date);
}

esp_err_t telemetry_history_get_today_date(
    char date[TELEMETRY_HISTORY_DATE_LENGTH])
{
    if (date == NULL) return ESP_ERR_INVALID_ARG;
    date[0] = '\0';
    return get_local_date(date) ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t telemetry_history_start(void)
{
#if SIBOS_CFG_STORAGE_TELEMETRY_ENABLE
    if (s_history_mutex != NULL) return ESP_ERR_INVALID_STATE;
    s_history_mutex = xSemaphoreCreateMutex();
    if (s_history_mutex == NULL) return ESP_ERR_NO_MEM;
    memset(&s_history_cache, 0, sizeof(s_history_cache));
    s_history_logged_date[0] = '\0';
    s_history_cache_ready = false;
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t telemetry_history_refresh_today(void)
{
#if SIBOS_CFG_STORAGE_TELEMETRY_ENABLE
    if (s_history_mutex == NULL) return ESP_ERR_INVALID_STATE;

    char date[TELEMETRY_HISTORY_DATE_LENGTH] = {0};
    if (!get_local_date(date)) return ESP_ERR_INVALID_STATE;

    telemetry_history_snapshot_t next = {0};
    esp_err_t error = telemetry_history_read_day(
        date, TELEMETRY_HISTORY_MISSING_UNAVAILABLE, &next);
    if (error != ESP_OK && error != ESP_ERR_NOT_FOUND) return error;

    if (xSemaphoreTake(s_history_mutex, pdMS_TO_TICKS(100)) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    s_history_cache = next;
    s_history_cache_ready = true;
    const bool report_loaded =
        next.file_available && strcmp(s_history_logged_date, date) != 0;
    if (report_loaded) {
        (void)strlcpy(s_history_logged_date, date,
                      sizeof(s_history_logged_date));
    }
    (void)xSemaphoreGive(s_history_mutex);

    if (report_loaded) {
        ESP_LOGI(TAG,
                 "Telemetry history loaded: date=%s points=%u truncated=%s",
                 date, (unsigned)next.count, next.truncated ? "yes" : "no");
    }
    return error;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t telemetry_history_copy_today(telemetry_history_snapshot_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    if (s_history_mutex == NULL) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_history_mutex, 0) != pdTRUE) return ESP_ERR_TIMEOUT;
    if (!s_history_cache_ready) {
        (void)xSemaphoreGive(s_history_mutex);
        return ESP_ERR_NOT_FOUND;
    }
    *out = s_history_cache;
    (void)xSemaphoreGive(s_history_mutex);
    return ESP_OK;
}

void telemetry_history_stop(void)
{
#if SIBOS_CFG_STORAGE_TELEMETRY_ENABLE
    if (s_history_mutex != NULL) {
        vSemaphoreDelete(s_history_mutex);
        s_history_mutex = NULL;
    }
    s_history_cache_ready = false;
#endif
}
