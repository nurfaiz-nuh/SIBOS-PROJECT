#include "telemetry_weather.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_crt_bundle.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "storage_manager.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#ifndef CONFIG_OPEN_METEO_REFRESH_INTERVAL_MINUTES
#define CONFIG_OPEN_METEO_REFRESH_INTERVAL_MINUTES 60
#endif

#define WEATHER_TASK_STACK_BYTES      8192U
#define WEATHER_TASK_PRIORITY         (tskIDLE_PRIORITY + 1U)
#define WEATHER_HTTP_TIMEOUT_MS       18000
#define WEATHER_HTTP_RX_BUFFER_BYTES  1024
#define WEATHER_HTTP_TX_BUFFER_BYTES  2048
#define WEATHER_RETRY_INTERVAL_MS     (5U * 60U * 1000U)
#define WEATHER_STARTUP_REFRESH_DELAY_MS 5000U
#define WEATHER_MIN_VALID_TIME_EPOCH  1735689600LL /* 2025-01-01 UTC */
#define WEATHER_CACHE_DIRECTORY       "SIBOS/Weather"
#define WEATHER_CACHE_PATH            STORAGE_MANAGER_SD_MOUNT_POINT "/SIBOS/Weather/open_meteo_cache.json"
#define WEATHER_CACHE_TEMP_PATH       STORAGE_MANAGER_SD_MOUNT_POINT "/SIBOS/Weather/open_meteo_cache.tmp"
#define WEATHER_CACHE_BACKUP_PATH     STORAGE_MANAGER_SD_MOUNT_POINT "/SIBOS/Weather/open_meteo_cache.bak"
#define WEATHER_CACHE_MAGIC           "SIBOS_WEATHER_CACHE_V1\n"

static const char *TAG = "telemetry_weather";

typedef struct {
    char *data;
    size_t capacity;
    size_t length;
    bool overflow;
} weather_response_t;

static SemaphoreHandle_t s_lock;
static TaskHandle_t s_worker;
static char *s_payload;
static size_t s_payload_length;
static bool s_started;
static bool s_configured;
static bool s_available;
static bool s_fetching;
static bool s_refresh_requested;
static uint32_t s_location_generation;
static double s_latitude;
static double s_longitude;
static char s_timezone[TELEMETRY_WEATHER_TIMEZONE_MAX + 1U];
static char s_last_error[40];
static int64_t s_last_attempt_us;
static int64_t s_last_success_us;
static int64_t s_last_success_epoch;
static bool s_cache_restored;
static bool s_cache_persisted;

/* The Open-Meteo payload is large; parse it only when the payload or local
 * forecast hour changes. The UI refresh timer can then copy this snapshot
 * without rescanning the full JSON document every 30 seconds. */
static EXT_RAM_BSS_ATTR telemetry_weather_snapshot_t s_snapshot_cache;
static bool s_snapshot_cache_valid;
static uint32_t s_payload_generation = 1U;
static uint32_t s_snapshot_cache_payload_generation;
static uint32_t s_snapshot_data_revision = 1U;
static char s_snapshot_cache_hour[17];

static void weather_snapshot_cache_invalidate(void)
{
    s_snapshot_cache_valid = false;
    s_snapshot_cache_hour[0] = '\0';
    ++s_payload_generation;
    if (s_payload_generation == 0U) ++s_payload_generation;
    ++s_snapshot_data_revision;
    if (s_snapshot_data_revision == 0U) ++s_snapshot_data_revision;
}

static void *weather_alloc(size_t size)
{
    void *memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == NULL) {
        memory = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return memory;
}

static bool timezone_is_valid(const char *timezone);

static bool weather_payload_is_valid(const char *payload, size_t length)
{
    return payload != NULL && length >= 2U && payload[0] == '{' &&
           payload[length - 1U] == '}' && memchr(payload, 0, length) == NULL &&
           strstr(payload, "\"daily\"") != NULL &&
           strstr(payload, "\"hourly\"") != NULL &&
           strstr(payload, "\"global_tilted_irradiance\"") != NULL &&
           strstr(payload, "\"time\"") != NULL;
}

static bool weather_cache_read_file(const char *path, char *payload,
                                    size_t capacity, size_t *payload_length,
                                    double *latitude, double *longitude,
                                    char *timezone, size_t timezone_capacity,
                                    int64_t *fetched_epoch)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) return false;
    bool valid = false;
    char line[96];
    if (fgets(line, sizeof(line), file) == NULL ||
        strcmp(line, WEATHER_CACHE_MAGIC) != 0) goto cleanup;
    if (fgets(line, sizeof(line), file) == NULL) goto cleanup;
    char *end = NULL;
    const double parsed_latitude = strtod(line, &end);
    if (end == line || (*end != '\n' && *end != 0) ||
        !isfinite(parsed_latitude) || parsed_latitude < -90.0 ||
        parsed_latitude > 90.0) goto cleanup;
    if (fgets(line, sizeof(line), file) == NULL) goto cleanup;
    end = NULL;
    const double parsed_longitude = strtod(line, &end);
    if (end == line || (*end != '\n' && *end != 0) ||
        !isfinite(parsed_longitude) || parsed_longitude < -180.0 ||
        parsed_longitude > 180.0) goto cleanup;
    if (fgets(line, sizeof(line), file) == NULL) goto cleanup;
    end = NULL;
    const long long parsed_epoch = strtoll(line, &end, 10);
    if (end == line || (*end != '\n' && *end != 0) || parsed_epoch < 0) goto cleanup;
    if (fgets(line, sizeof(line), file) == NULL) goto cleanup;
    end = NULL;
    const unsigned long parsed_length = strtoul(line, &end, 10);
    if (end == line || (*end != '\n' && *end != 0) ||
        parsed_length < 2U || parsed_length >= capacity ||
        parsed_length > TELEMETRY_WEATHER_JSON_MAX) goto cleanup;
    if (fgets(line, sizeof(line), file) == NULL) goto cleanup;
    const size_t timezone_length = strcspn(line, "\r\n");
    if (timezone_length == 0U || timezone_length >= timezone_capacity) goto cleanup;
    line[timezone_length] = 0;
    if (!timezone_is_valid(line)) goto cleanup;
    const long payload_offset = ftell(file);
    if (payload_offset < 0 || fseek(file, 0, SEEK_END) != 0) goto cleanup;
    const long file_end = ftell(file);
    if (file_end < payload_offset ||
        (unsigned long)(file_end - payload_offset) != parsed_length ||
        fseek(file, payload_offset, SEEK_SET) != 0) goto cleanup;
    const size_t length = (size_t)parsed_length;
    if (fread(payload, 1U, length, file) != length) goto cleanup;
    payload[length] = 0;
    if (!weather_payload_is_valid(payload, length)) goto cleanup;
    *latitude = parsed_latitude;
    *longitude = parsed_longitude;
    (void)strlcpy(timezone, line, timezone_capacity);
    *fetched_epoch = (int64_t)parsed_epoch;
    *payload_length = length;
    valid = true;
cleanup:
    (void)fclose(file);
    return valid;
}

static esp_err_t weather_cache_load(void)
{
    if (!storage_manager_sd_is_enabled()) return ESP_ERR_NOT_SUPPORTED;
    esp_err_t error = storage_manager_sd_ensure_mounted();
    if (error != ESP_OK) return error;
    error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return error;
    double latitude = 0.0, longitude = 0.0;
    char timezone[TELEMETRY_WEATHER_TIMEZONE_MAX + 1U] = {0};
    int64_t fetched_epoch = 0;
    size_t payload_length = 0U;
    bool restored = weather_cache_read_file(
        WEATHER_CACHE_PATH, s_payload, TELEMETRY_WEATHER_JSON_MAX,
        &payload_length, &latitude, &longitude, timezone, sizeof(timezone),
        &fetched_epoch);
    if (!restored) {
        restored = weather_cache_read_file(
            WEATHER_CACHE_BACKUP_PATH, s_payload, TELEMETRY_WEATHER_JSON_MAX,
            &payload_length, &latitude, &longitude, timezone, sizeof(timezone),
            &fetched_epoch);
        if (restored) ESP_LOGW(TAG, "Primary weather cache unavailable; restored backup copy");
    }
    storage_manager_sd_io_unlock();
    if (!restored) return ESP_ERR_NOT_FOUND;
    s_payload_length = payload_length;
    weather_snapshot_cache_invalidate();
    s_available = true;
    s_configured = true;
    s_latitude = latitude;
    s_longitude = longitude;
    (void)strlcpy(s_timezone, timezone, sizeof(s_timezone));
    s_last_success_epoch = fetched_epoch;
    s_cache_restored = true;
    s_cache_persisted = true;
    const int64_t now_epoch = (int64_t)time(NULL);
    const int64_t now_us = esp_timer_get_time();
    if (fetched_epoch > 0 && now_epoch >= WEATHER_MIN_VALID_TIME_EPOCH &&
        now_epoch >= fetched_epoch) {
        s_last_success_us = now_us - (now_epoch - fetched_epoch) * 1000000LL;
    }
    ESP_LOGI(TAG, "Restored weather cache from SD: %.4f, %.4f (%u bytes)",
             latitude, longitude, (unsigned)payload_length);
    return ESP_OK;
}

static esp_err_t weather_cache_save(const char *payload, size_t payload_length,
                                    double latitude, double longitude,
                                    const char *timezone, int64_t fetched_epoch)
{
    if (!storage_manager_sd_is_enabled()) return ESP_ERR_NOT_SUPPORTED;
    if (!weather_payload_is_valid(payload, payload_length) ||
        !timezone_is_valid(timezone)) return ESP_ERR_INVALID_ARG;
    esp_err_t error = storage_manager_sd_ensure_directory(WEATHER_CACHE_DIRECTORY);
    if (error != ESP_OK) return error;
    error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return error;
    FILE *file = fopen(WEATHER_CACHE_TEMP_PATH, "wb");
    if (file == NULL) {
        storage_manager_sd_io_unlock();
        return ESP_FAIL;
    }
    char header[256];
    const int header_length = snprintf(
        header, sizeof(header), WEATHER_CACHE_MAGIC "%.6f\n%.6f\n%lld\n%u\n%s\n",
        latitude, longitude, (long long)fetched_epoch,
        (unsigned)payload_length, timezone);
    bool write_ok = header_length > 0 && (size_t)header_length < sizeof(header) &&
        fwrite(header, 1U, (size_t)header_length, file) == (size_t)header_length &&
        fwrite(payload, 1U, payload_length, file) == payload_length &&
        fflush(file) == 0 && fsync(fileno(file)) == 0;
    if (fclose(file) != 0) write_ok = false;
    if (!write_ok) {
        (void)remove(WEATHER_CACHE_TEMP_PATH);
        storage_manager_sd_io_unlock();
        return ESP_FAIL;
    }
    (void)remove(WEATHER_CACHE_BACKUP_PATH);
    bool moved_previous = false;
    if (rename(WEATHER_CACHE_PATH, WEATHER_CACHE_BACKUP_PATH) == 0) {
        moved_previous = true;
    } else if (errno != ENOENT) {
        (void)remove(WEATHER_CACHE_TEMP_PATH);
        storage_manager_sd_io_unlock();
        return ESP_FAIL;
    }
    if (rename(WEATHER_CACHE_TEMP_PATH, WEATHER_CACHE_PATH) != 0) {
        if (moved_previous) (void)rename(WEATHER_CACHE_BACKUP_PATH, WEATHER_CACHE_PATH);
        (void)remove(WEATHER_CACHE_TEMP_PATH);
        storage_manager_sd_io_unlock();
        return ESP_FAIL;
    }
    storage_manager_sd_io_unlock();
    storage_manager_sd_stats_invalidate();
    return ESP_OK;
}

static bool timezone_is_valid(const char *timezone)
{
    if (timezone == NULL || timezone[0] == '\0') return false;
    const size_t length = strnlen(timezone, TELEMETRY_WEATHER_TIMEZONE_MAX + 1U);
    if (length == 0U || length > TELEMETRY_WEATHER_TIMEZONE_MAX) return false;
    for (size_t index = 0U; index < length; ++index) {
        const unsigned char value = (unsigned char)timezone[index];
        const bool allowed = (value >= 'a' && value <= 'z') ||
                             (value >= 'A' && value <= 'Z') ||
                             (value >= '0' && value <= '9') ||
                             value == '/' || value == '_' ||
                             value == '-' || value == '+';
        if (!allowed) return false;
    }
    return true;
}

static esp_err_t weather_http_event(esp_http_client_event_t *event)
{
    if (event == NULL || event->user_data == NULL) return ESP_FAIL;
    weather_response_t *response = event->user_data;
    if (event->event_id == HTTP_EVENT_ON_DATA && event->data != NULL &&
        event->data_len > 0) {
        const size_t incoming = (size_t)event->data_len;
        if (incoming >= response->capacity ||
            response->length > response->capacity - incoming - 1U) {
            response->overflow = true;
            return ESP_FAIL;
        }
        memcpy(response->data + response->length, event->data, incoming);
        response->length += incoming;
        response->data[response->length] = '\0';
    }
    return ESP_OK;
}

static esp_err_t timezone_encode(const char *input, char *output,
                                 size_t capacity)
{
    static const char hex[] = "0123456789ABCDEF";
    if (input == NULL || output == NULL || capacity == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t used = 0U;
    for (size_t index = 0U; input[index] != '\0'; ++index) {
        const unsigned char value = (unsigned char)input[index];
        const bool safe = (value >= 'a' && value <= 'z') ||
                          (value >= 'A' && value <= 'Z') ||
                          (value >= '0' && value <= '9') ||
                          value == '-' || value == '_' || value == '.';
        const size_t required = safe ? 1U : 3U;
        if (used + required >= capacity) return ESP_ERR_INVALID_SIZE;
        if (safe) {
            output[used++] = (char)value;
        } else {
            output[used++] = '%';
            output[used++] = hex[value >> 4];
            output[used++] = hex[value & 0x0fU];
        }
    }
    output[used] = '\0';
    return ESP_OK;
}

static esp_err_t weather_fetch(double latitude, double longitude,
                               const char *timezone, char *output,
                               size_t capacity, size_t *output_length)
{
    if (output == NULL || capacity < 2U || output_length == NULL ||
        !isfinite(latitude) || !isfinite(longitude) ||
        latitude < -90.0 || latitude > 90.0 ||
        longitude < -180.0 || longitude > 180.0 ||
        !timezone_is_valid(timezone)) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Verified TLS certificate validity requires a usable wall clock. */
    if ((int64_t)time(NULL) < WEATHER_MIN_VALID_TIME_EPOCH) {
        ESP_LOGW(TAG, "System time is not set; refusing verified HTTPS request");
        return ESP_ERR_INVALID_STATE;
    }

    char encoded_timezone[(TELEMETRY_WEATHER_TIMEZONE_MAX * 3U) + 1U] = {0};
    esp_err_t error = timezone_encode(timezone, encoded_timezone,
                                      sizeof(encoded_timezone));
    if (error != ESP_OK) return error;

    char url[1024] = {0};
    const int url_length = snprintf(
        url, sizeof(url),
        "https://api.open-meteo.com/v1/forecast"
        "?latitude=%.6f&longitude=%.6f"
        "&hourly=shortwave_radiation,direct_radiation,diffuse_radiation,"
        "direct_normal_irradiance,global_tilted_irradiance,temperature_2m,"
        "relative_humidity_2m,dew_point_2m,cloud_cover,cloud_cover_low,"
        "cloud_cover_mid,cloud_cover_high,precipitation_probability,"
        "precipitation,rain,showers,wind_speed_10m,wind_gusts_10m,weather_code,is_day"
        "&daily=shortwave_radiation_sum,temperature_2m_mean,temperature_2m_max,"
        "temperature_2m_min,precipitation_sum,precipitation_probability_max,"
        "sunshine_duration,sunrise,sunset,wind_speed_10m_max,cloud_cover_mean,"
        "relative_humidity_2m_mean,dew_point_2m_mean,weather_code"
        "&past_days=15&forecast_days=16&timezone=%s"
        "&temperature_unit=celsius&wind_speed_unit=kmh&precipitation_unit=mm"
        "&tilt=%d&azimuth=%d",
        latitude, longitude, encoded_timezone,
        CONFIG_OPEN_METEO_PANEL_TILT_DEGREES,
        CONFIG_OPEN_METEO_PANEL_AZIMUTH_DEGREES);
    if (url_length < 0 || (size_t)url_length >= sizeof(url)) {
        return ESP_ERR_INVALID_SIZE;
    }

    weather_response_t response = {
        .data = output,
        .capacity = capacity,
        .length = 0U,
        .overflow = false,
    };
    output[0] = '\0';

    const esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .event_handler = weather_http_event,
        .user_data = &response,
        .timeout_ms = WEATHER_HTTP_TIMEOUT_MS,
        .buffer_size = WEATHER_HTTP_RX_BUFFER_BYTES,
        .buffer_size_tx = WEATHER_HTTP_TX_BUFFER_BYTES,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = false,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) return ESP_ERR_NO_MEM;

    error = esp_http_client_perform(client);
    const int status_code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (response.overflow) return ESP_ERR_INVALID_SIZE;
    if (error != ESP_OK) return error;
    if (status_code != 200) {
        ESP_LOGW(TAG, "Open-Meteo returned HTTP %d", status_code);
        return ESP_FAIL;
    }
    if (!weather_payload_is_valid(output, response.length)) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *output_length = response.length;
    return ESP_OK;
}

static void weather_worker_task(void *argument)
{
    (void)argument;
    const uint32_t refresh_ms =
        (uint32_t)CONFIG_OPEN_METEO_REFRESH_INTERVAL_MINUTES * 60U * 1000U;

    uint32_t next_interval_ms = s_cache_restored
        ? WEATHER_STARTUP_REFRESH_DELAY_MS : refresh_ms;
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(next_interval_ms));
        if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) continue;

        const int64_t now_us = esp_timer_get_time();
        const bool interval_elapsed = s_last_attempt_us == 0 ||
            (now_us >= s_last_attempt_us &&
             (uint64_t)(now_us - s_last_attempt_us) >=
                 (uint64_t)next_interval_ms * 1000ULL);
        const bool should_fetch = s_configured &&
                                  (s_refresh_requested || interval_elapsed);
        s_refresh_requested = false;
        if (!should_fetch) {
            xSemaphoreGive(s_lock);
            continue;
        }

        const double latitude = s_latitude;
        const double longitude = s_longitude;
        const uint32_t generation = s_location_generation;
        char timezone[sizeof(s_timezone)] = {0};
        memcpy(timezone, s_timezone, sizeof(timezone));
        s_fetching = true;
        s_last_attempt_us = now_us;
        xSemaphoreGive(s_lock);

        char *download = weather_alloc(TELEMETRY_WEATHER_JSON_MAX);
        size_t download_length = 0U;
        esp_err_t error = download != NULL
            ? weather_fetch(latitude, longitude, timezone, download,
                            TELEMETRY_WEATHER_JSON_MAX, &download_length)
            : ESP_ERR_NO_MEM;

        bool retry_for_new_location = false;
        bool fetched_current_location = false;
        bool fetch_failed = error != ESP_OK;
        if (xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
            s_fetching = false;
            if (generation != s_location_generation) {
                /* A newer location arrived while the HTTPS request was active. */
                s_refresh_requested = true;
                retry_for_new_location = true;
            } else if (error == ESP_OK && s_payload != NULL) {
                memcpy(s_payload, download, download_length + 1U);
                s_payload_length = download_length;
                weather_snapshot_cache_invalidate();
                s_available = true;
                s_last_success_us = esp_timer_get_time();
                s_last_success_epoch = (int64_t)time(NULL);
                s_cache_restored = false;
                s_cache_persisted = false;
                s_last_error[0] = '\0';
                fetched_current_location = true;
                ESP_LOGI(TAG,
                         "Open-Meteo updated: %.4f, %.4f (%u bytes)",
                         latitude, longitude, (unsigned)download_length);
            } else {
                (void)snprintf(s_last_error, sizeof(s_last_error), "%s",
                               esp_err_to_name(error));
                ESP_LOGW(TAG, "Open-Meteo update failed: %s",
                         esp_err_to_name(error));
            }
            xSemaphoreGive(s_lock);
        }
        if (fetched_current_location) {
            const int64_t fetched_epoch = (int64_t)time(NULL);
            const esp_err_t cache_error = weather_cache_save(
                download, download_length, latitude, longitude, timezone,
                fetched_epoch);
            if (xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
                if (generation == s_location_generation) {
                    s_cache_persisted = cache_error == ESP_OK;
                    s_last_success_epoch = fetched_epoch;
                }
                xSemaphoreGive(s_lock);
            }
            if (cache_error == ESP_OK) {
                ESP_LOGI(TAG, "Weather forecast persisted to SD cache");
            } else if (cache_error != ESP_ERR_NOT_SUPPORTED) {
                ESP_LOGW(TAG, "Could not persist weather cache: %s",
                         esp_err_to_name(cache_error));
            }
        }
        if (download != NULL) heap_caps_free(download);
        next_interval_ms = fetch_failed ? WEATHER_RETRY_INTERVAL_MS : refresh_ms;
        if (retry_for_new_location) xTaskNotifyGive(s_worker);
    }
}

esp_err_t telemetry_weather_start(void)
{
    if (s_started) return ESP_OK;

    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) return ESP_ERR_NO_MEM;
    s_payload = weather_alloc(TELEMETRY_WEATHER_JSON_MAX);
    if (s_payload == NULL) {
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
        return ESP_ERR_NO_MEM;
    }
    s_payload[0] = '\0';
    const esp_err_t cache_error = weather_cache_load();
    if (cache_error == ESP_OK) {
        ESP_LOGI(TAG, "Persistent forecast is available before network refresh");
    } else if (cache_error != ESP_ERR_NOT_FOUND &&
               cache_error != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "Weather cache restore skipped: %s",
                 esp_err_to_name(cache_error));
    }

    const BaseType_t created = xTaskCreate(
        weather_worker_task, "open_meteo", WEATHER_TASK_STACK_BYTES,
        NULL, WEATHER_TASK_PRIORITY, &s_worker);
    if (created != pdPASS) {
        heap_caps_free(s_payload);
        s_payload = NULL;
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
        s_worker = NULL;
        return ESP_ERR_NO_MEM;
    }

    s_started = true;
    if (s_configured) {
        /* Let the STA/DNS stack settle before the first restored-cache refresh. */
        s_refresh_requested = true;
    }
    ESP_LOGI(TAG, "Open-Meteo worker started (%u-minute refresh interval)",
             (unsigned)CONFIG_OPEN_METEO_REFRESH_INTERVAL_MINUTES);
    return ESP_OK;
}

esp_err_t telemetry_weather_get_status(telemetry_weather_status_t *status)
{
    if (status == NULL) return ESP_ERR_INVALID_ARG;
    memset(status, 0, sizeof(*status));
    if (!s_started || s_lock == NULL) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return ESP_FAIL;
    const int64_t now_us = esp_timer_get_time();
    status->started = s_started;
    status->configured = s_configured;
    status->available = s_available;
    status->fetching = s_fetching;
    status->refresh_queued = s_refresh_requested;
    status->attempted = s_last_attempt_us > 0;
    status->has_success = s_last_success_us > 0 || s_last_success_epoch > 0;
    status->latitude = s_latitude;
    status->longitude = s_longitude;
    (void)strlcpy(status->timezone, s_timezone, sizeof(status->timezone));
    (void)strlcpy(status->last_error, s_last_error, sizeof(status->last_error));
    if (s_last_attempt_us > 0 && now_us >= s_last_attempt_us) status->last_attempt_age_seconds = (uint64_t)(now_us - s_last_attempt_us) / 1000000ULL;
    if (s_last_success_us > 0 && now_us >= s_last_success_us) status->last_success_age_seconds = (uint64_t)(now_us - s_last_success_us) / 1000000ULL;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

esp_err_t telemetry_weather_set_location(double latitude, double longitude,
                                         const char *timezone)
{
    if (!isfinite(latitude) || !isfinite(longitude) ||
        latitude < -90.0 || latitude > 90.0 ||
        longitude < -180.0 || longitude > 180.0 ||
        !timezone_is_valid(timezone)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_started || s_lock == NULL || s_worker == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return ESP_FAIL;

    const bool changed = !s_configured ||
        fabs(s_latitude - latitude) > 0.0000005 ||
        fabs(s_longitude - longitude) > 0.0000005 ||
        strcmp(s_timezone, timezone) != 0;
    s_latitude = latitude;
    s_longitude = longitude;
    (void)snprintf(s_timezone, sizeof(s_timezone), "%s", timezone);
    s_configured = true;
    if (changed) {
        ++s_location_generation;
        s_available = false;
        s_payload_length = 0U;
        s_payload[0] = '\0';
        weather_snapshot_cache_invalidate();
        s_last_success_us = 0;
        s_last_success_epoch = 0;
        s_cache_restored = false;
        s_cache_persisted = false;
    }
    s_last_error[0] = '\0';
    s_refresh_requested = true;
    xSemaphoreGive(s_lock);
    xTaskNotifyGive(s_worker);
    return ESP_OK;
}

esp_err_t telemetry_weather_request_refresh(void)
{
    if (!s_started || s_lock == NULL || s_worker == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return ESP_FAIL;
    if (!s_configured) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_NOT_FOUND;
    }
    s_refresh_requested = true;
    xSemaphoreGive(s_lock);
    xTaskNotifyGive(s_worker);
    return ESP_OK;
}

esp_err_t telemetry_weather_format_json(char *buffer, size_t capacity,
                                        size_t *length)
{
    if (buffer == NULL || capacity == 0U || length == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *length = 0U;
    if (!s_started || s_lock == NULL) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return ESP_FAIL;

    const char *status = !s_configured ? "not_configured" :
                         s_fetching ? "fetching" :
                         s_available ? (s_last_error[0] != '\0' ? "stale" :
                                        (s_cache_restored ? "restored" : "ready")) :
                         s_last_error[0] != '\0' ? "error" : "queued";
    const int64_t now_epoch = (int64_t)time(NULL);
    const bool age_known = s_last_success_epoch > 0 &&
                           now_epoch >= WEATHER_MIN_VALID_TIME_EPOCH &&
                           now_epoch >= s_last_success_epoch;
    char updated_age[32] = "null";
    char fetched_epoch[32] = "null";
    if (age_known) {
        (void)snprintf(updated_age, sizeof(updated_age), "%llu",
                       (unsigned long long)(now_epoch - s_last_success_epoch));
    }
    if (s_last_success_epoch > 0) {
        (void)snprintf(fetched_epoch, sizeof(fetched_epoch), "%lld",
                       (long long)s_last_success_epoch);
    }

    const char *error_prefix = s_last_error[0] != '\0' ? "\"" : "null";
    const char *error_suffix = s_last_error[0] != '\0' ? "\"" : "";
    const char *error_text = s_last_error[0] != '\0' ? s_last_error : "";
    char latitude[24] = "null";
    char longitude[24] = "null";
    char timezone[TELEMETRY_WEATHER_TIMEZONE_MAX + 4U] = "null";
    if (s_configured) {
        (void)snprintf(latitude, sizeof(latitude), "%.6f", s_latitude);
        (void)snprintf(longitude, sizeof(longitude), "%.6f", s_longitude);
        (void)snprintf(timezone, sizeof(timezone), "\"%s\"", s_timezone);
    }

    int written;
    if (s_available && s_payload != NULL && s_payload_length > 0U) {
        written = snprintf(buffer, capacity,
            "{\"available\":true,\"configured\":true,\"fetching\":%s,"
            "\"status\":\"%s\",\"latitude\":%s,\"longitude\":%s,"
            "\"timezone\":%s,\"updated_ago_s\":%s,\"fetched_at_epoch\":%s,"
            "\"cache_restored\":%s,\"cache_persisted\":%s,"
            "\"last_error\":%s%s%s,\"source\":\"Open-Meteo\","
            "\"solar_config\":{\"panel_rated_power_wp\":%d,"
            "\"panel_tilt_deg\":%d,\"panel_azimuth_deg\":%d,"
            "\"performance_ratio_percent\":%d,"
            "\"panel_direction\":\"South\",\"mounting\":\"fixed\"},"
            "\"data\":%s}",
            s_fetching ? "true" : "false", status, latitude, longitude,
            timezone, updated_age, fetched_epoch,
            s_cache_restored ? "true" : "false",
            s_cache_persisted ? "true" : "false",
            error_prefix, error_text, error_suffix,
            CONFIG_OPEN_METEO_PANEL_RATED_POWER_W,
            CONFIG_OPEN_METEO_PANEL_TILT_DEGREES,
            CONFIG_OPEN_METEO_PANEL_AZIMUTH_DEGREES,
            CONFIG_OPEN_METEO_PANEL_PERFORMANCE_RATIO_PERCENT, s_payload);
    } else {
        written = snprintf(buffer, capacity,
            "{\"available\":false,\"configured\":%s,\"fetching\":%s,"
            "\"status\":\"%s\",\"latitude\":%s,\"longitude\":%s,"
            "\"timezone\":%s,\"updated_ago_s\":null,\"fetched_at_epoch\":null,"
            "\"cache_restored\":false,\"cache_persisted\":false,"
            "\"last_error\":%s%s%s,\"source\":\"Open-Meteo\","
            "\"solar_config\":{\"panel_rated_power_wp\":%d,"
            "\"panel_tilt_deg\":%d,\"panel_azimuth_deg\":%d,"
            "\"performance_ratio_percent\":%d,"
            "\"panel_direction\":\"South\",\"mounting\":\"fixed\"},"
            "\"data\":null}",
            s_configured ? "true" : "false",
            s_fetching ? "true" : "false", status, latitude, longitude,
            timezone, error_prefix, error_text, error_suffix,
            CONFIG_OPEN_METEO_PANEL_RATED_POWER_W,
            CONFIG_OPEN_METEO_PANEL_TILT_DEGREES,
            CONFIG_OPEN_METEO_PANEL_AZIMUTH_DEGREES,
            CONFIG_OPEN_METEO_PANEL_PERFORMANCE_RATIO_PERCENT);
    }
    xSemaphoreGive(s_lock);
    if (written < 0 || (size_t)written >= capacity) return ESP_ERR_INVALID_SIZE;
    *length = (size_t)written;
    return ESP_OK;
}


typedef struct { const char *cursor; const char *end; } weather_json_array_t;

static const char *weather_json_skip_space(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    return p;
}

static bool weather_json_find_object(const char *json, const char *name,
                                     const char **start, const char **finish)
{
    char key[24];
    if (json == NULL || name == NULL || start == NULL || finish == NULL) return false;
    int n = snprintf(key, sizeof(key), "\"%s\"", name);
    if (n < 0 || (size_t)n >= sizeof(key)) return false;
    const char *at = strstr(json, key);
    if (at == NULL) return false;
    const char *p = strchr(at + n, ':');
    if (p == NULL) return false;
    p = weather_json_skip_space(p + 1, p + strlen(p));
    if (*p != '{') return false;
    *start = p + 1;
    bool quoted = false, escaped = false;
    unsigned depth = 1;
    for (++p; *p != '\0'; ++p) {
        if (quoted) {
            if (escaped) escaped = false;
            else if (*p == '\\') escaped = true;
            else if (*p == '"') quoted = false;
        } else if (*p == '"') quoted = true;
        else if (*p == '{') ++depth;
        else if (*p == '}' && --depth == 0) {
            *finish = p;
            return true;
        }
    }
    return false;
}

static bool weather_json_find_array(const char *start, const char *finish,
                                    const char *name, weather_json_array_t *array)
{
    char key[40];
    if (start == NULL || finish == NULL || array == NULL) return false;
    int n = snprintf(key, sizeof(key), "\"%s\"", name);
    if (n < 0 || (size_t)n >= sizeof(key)) return false;
    const char *at = start;
    while (at < finish) {
        at = strstr(at, key);
        if (at == NULL || at >= finish) return false;
        const char *colon = memchr(at + n, ':', (size_t)(finish - (at + n)));
        if (colon == NULL) return false;
        const char *p = weather_json_skip_space(colon + 1, finish);
        if (p < finish && *p == '[') {
            array->cursor = p + 1;
            array->end = finish;
            return true;
        }
        at += n;
    }
    return false;
}

static bool weather_json_next_string(weather_json_array_t *array,
                                     char *out, size_t capacity)
{
    if (array == NULL || out == NULL || capacity == 0) return false;
    const char *p = weather_json_skip_space(array->cursor, array->end);
    if (p >= array->end || *p != '"') return false;
    ++p;
    size_t used = 0;
    while (p < array->end && *p != '"') {
        char ch = *p++;
        if (ch == '\\' && p < array->end) ch = *p++;
        if (used + 1 < capacity) out[used++] = ch;
    }
    if (p >= array->end || *p != '"') return false;
    out[used] = '\0';
    p = weather_json_skip_space(p + 1, array->end);
    if (p < array->end && *p == ',') ++p;
    array->cursor = p;
    return used != 0;
}

static bool weather_json_next_number(weather_json_array_t *array, double *value)
{
    if (array == NULL || value == NULL) return false;
    const char *p = weather_json_skip_space(array->cursor, array->end);
    if (p >= array->end || *p == ']') return false;
    bool valid = true;
    if ((size_t)(array->end - p) >= 4 && strncmp(p, "null", 4) == 0) {
        *value = NAN; p += 4; valid = false;
    } else if ((size_t)(array->end - p) >= 4 && strncmp(p, "true", 4) == 0) {
        *value = 1.0; p += 4;
    } else if ((size_t)(array->end - p) >= 5 && strncmp(p, "false", 5) == 0) {
        *value = 0.0; p += 5;
    } else {
        char *end = NULL;
        *value = strtod(p, &end);
        if (end == p || end > array->end) return false;
        p = end;
        if (!isfinite(*value)) valid = false;
    }
    p = weather_json_skip_space(p, array->end);
    if (p < array->end && *p == ',') ++p;
    array->cursor = p;
    return valid;
}

static void weather_read_number(weather_json_array_t *array, double *value)
{
    if (!weather_json_next_number(array, value)) *value = NAN;
}

static void weather_read_string(weather_json_array_t *array, char *value, size_t size)
{
    if (!weather_json_next_string(array, value, size)) value[0] = '\0';
}

static float weather_to_float(double value)
{
    return isfinite(value) ? (float)value : NAN;
}

/* Convert an ISO date to a monotonically increasing Gregorian day number. */
static int32_t weather_date_day_number(const char *date)
{
    if (date == NULL || strlen(date) < 10U ||
        date[4] != '-' || date[7] != '-') {
        return INT32_MIN;
    }

    for (size_t i = 0U; i < 10U; ++i) {
        if (i == 4U || i == 7U) continue;
        if (date[i] < '0' || date[i] > '9') return INT32_MIN;
    }

    const int year = (date[0] - '0') * 1000 +
                     (date[1] - '0') * 100 +
                     (date[2] - '0') * 10 +
                     (date[3] - '0');
    const int month = (date[5] - '0') * 10 + (date[6] - '0');
    const int day = (date[8] - '0') * 10 + (date[9] - '0');
    static const int16_t days_before_month[12] = {
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
    };

    if (year < 1 || month < 1 || month > 12 || day < 1) return INT32_MIN;
    const bool leap_year = (year % 4 == 0 && year % 100 != 0) ||
                           (year % 400 == 0);
    int days_in_month = month == 2 && leap_year
        ? 29 : (month == 2 ? 28 :
            (month == 4 || month == 6 || month == 9 || month == 11 ? 30 : 31));
    if (day > days_in_month) return INT32_MIN;

    const int32_t previous_year = (int32_t)year - 1;
    int32_t result = previous_year * 365 +
                     previous_year / 4 - previous_year / 100 +
                     previous_year / 400;
    result += days_before_month[month - 1] + day - 1;
    if (leap_year && month > 2) ++result;
    return result;
}

static void weather_init_hour(telemetry_weather_hour_t *hour)
{
    memset(hour, 0, sizeof(*hour));
    hour->temperature_c = hour->precipitation_probability = NAN;
    hour->precipitation_mm = hour->rain_mm = NAN;
    hour->relative_humidity_percent = hour->cloud_cover_percent = NAN;
    hour->wind_speed_kmh = NAN;
    hour->weather_code = -1;
}

static void weather_init_day(telemetry_weather_day_t *day)
{
    memset(day, 0, sizeof(*day));
    day->temperature_max_c = day->temperature_min_c = NAN;
    day->precipitation_sum_mm = day->precipitation_probability_max = NAN;
    day->wind_speed_max_kmh = day->relative_humidity_mean_percent = NAN;
    day->gti_exposure_kwh_m2 = day->ghi_exposure_kwh_m2 = day->pv_estimate_kwh = NAN;
    day->weather_code = -1;
}

static void weather_snapshot_set_status(telemetry_weather_snapshot_t *snapshot,
                                        int64_t now_epoch)
{
    snapshot->started = s_started;
    snapshot->configured = s_configured;
    snapshot->available = s_available;
    snapshot->fetching = s_fetching;
    snapshot->cache_restored = s_cache_restored;
    snapshot->latitude = s_latitude;
    snapshot->longitude = s_longitude;
    strlcpy(snapshot->timezone, s_timezone, sizeof(snapshot->timezone));
    strlcpy(snapshot->last_error, s_last_error, sizeof(snapshot->last_error));
    snapshot->updated_age_seconds = 0U;
    if (s_last_success_epoch > 0 && now_epoch >= s_last_success_epoch) {
        snapshot->updated_age_seconds = (uint64_t)(now_epoch - s_last_success_epoch);
    }
    snapshot->data_revision = s_snapshot_data_revision;
}

esp_err_t telemetry_weather_copy_snapshot(telemetry_weather_snapshot_t *snapshot)
{
    if (snapshot == NULL) return ESP_ERR_INVALID_ARG;
    memset(snapshot, 0, sizeof(*snapshot));
    weather_init_hour(&snapshot->current);
    for (size_t i = 0; i < TELEMETRY_WEATHER_HOURLY_COUNT; ++i)
        weather_init_hour(&snapshot->hourly[i]);
    for (size_t i = 0; i < TELEMETRY_WEATHER_DAILY_COUNT; ++i)
        weather_init_day(&snapshot->daily[i]);
    for (size_t i = 0; i < 24; ++i) {
        snapshot->today_ghi_w_m2[i] = NAN;
        snapshot->today_gti_w_m2[i] = NAN;
    }
    for (size_t i = 0U; i < TELEMETRY_WEATHER_CHART_HOURS; ++i) {
        telemetry_weather_chart_hour_t *hour = &snapshot->chart_hours[i];
        hour->ghi_w_m2 = hour->gti_w_m2 = NAN;
        hour->temperature_c = hour->wind_speed_kmh = NAN;
        hour->relative_humidity_percent = NAN;
        hour->precipitation_probability = hour->precipitation_mm = NAN;
    }

    if (!s_started || s_lock == NULL) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return ESP_FAIL;
    const int64_t now_epoch = (int64_t)time(NULL);
    weather_snapshot_set_status(snapshot, now_epoch);
    if (!s_available || s_payload == NULL || s_payload_length == 0) {
        xSemaphoreGive(s_lock);
        return ESP_OK;
    }

    /* The hourly window advances with local time even when the payload is
     * unchanged, so keep one parsed version per forecast hour. */
    char now_hour[17] = {0}, today[11] = {0};
    int32_t utc_offset_seconds = 0;
    const char *offset_key = strstr(s_payload, "\"utc_offset_seconds\"");
    if (offset_key != NULL) {
        const char *colon = strchr(offset_key, ':');
        if (colon != NULL) {
            char *end = NULL;
            long parsed = strtol(colon + 1, &end, 10);
            if (end != colon + 1 && parsed > -86400L && parsed < 86400L)
                utc_offset_seconds = (int32_t)parsed;
        }
    }
    time_t weather_local_epoch = (time_t)(now_epoch + utc_offset_seconds);
    struct tm local_now;
    if (gmtime_r(&weather_local_epoch, &local_now) != NULL) {
        strftime(now_hour, sizeof(now_hour), "%Y-%m-%dT%H", &local_now);
        strftime(today, sizeof(today), "%Y-%m-%d", &local_now);
    }
    bool clock_valid = now_hour[0] != '\0' && today[0] != '\0';
    const int32_t today_day_number = clock_valid
        ? weather_date_day_number(today) : INT32_MIN;

    if (s_snapshot_cache_valid &&
        s_snapshot_cache_payload_generation == s_payload_generation &&
        strcmp(s_snapshot_cache_hour, now_hour) != 0) {
        ++s_snapshot_data_revision;
        if (s_snapshot_data_revision == 0U) ++s_snapshot_data_revision;
        s_snapshot_cache_valid = false;
    }
    if (s_snapshot_cache_valid &&
        s_snapshot_cache_payload_generation == s_payload_generation &&
        strcmp(s_snapshot_cache_hour, now_hour) == 0) {
        *snapshot = s_snapshot_cache;
        weather_snapshot_set_status(snapshot, now_epoch);
        xSemaphoreGive(s_lock);
        return ESP_OK;
    }

    const char *hs, *he, *ds, *de;
    if (!weather_json_find_object(s_payload, "hourly", &hs, &he) ||
        !weather_json_find_object(s_payload, "daily", &ds, &de)) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_RESPONSE;
    }

    weather_json_array_t ht, htemp, hcode, hday, hprob, hprecip, hrain;
    weather_json_array_t hhumidity, hcloud, hwind, hghi, hgti;
    bool hourly_ok =
        weather_json_find_array(hs, he, "time", &ht) &&
        weather_json_find_array(hs, he, "temperature_2m", &htemp) &&
        weather_json_find_array(hs, he, "weather_code", &hcode) &&
        weather_json_find_array(hs, he, "is_day", &hday) &&
        weather_json_find_array(hs, he, "precipitation_probability", &hprob) &&
        weather_json_find_array(hs, he, "precipitation", &hprecip) &&
        weather_json_find_array(hs, he, "rain", &hrain) &&
        weather_json_find_array(hs, he, "relative_humidity_2m", &hhumidity) &&
        weather_json_find_array(hs, he, "cloud_cover", &hcloud) &&
        weather_json_find_array(hs, he, "wind_speed_10m", &hwind) &&
        weather_json_find_array(hs, he, "shortwave_radiation", &hghi) &&
        weather_json_find_array(hs, he, "global_tilted_irradiance", &hgti);

    weather_json_array_t dt, dtmax, dtmin, dprecip, dprob, dcode;
    weather_json_array_t dsunrise, dsunset, dwind, dhumidity, dshortwave;
    bool daily_ok =
        weather_json_find_array(ds, de, "time", &dt) &&
        weather_json_find_array(ds, de, "temperature_2m_max", &dtmax) &&
        weather_json_find_array(ds, de, "temperature_2m_min", &dtmin) &&
        weather_json_find_array(ds, de, "precipitation_sum", &dprecip) &&
        weather_json_find_array(ds, de, "precipitation_probability_max", &dprob) &&
        weather_json_find_array(ds, de, "weather_code", &dcode) &&
        weather_json_find_array(ds, de, "sunrise", &dsunrise) &&
        weather_json_find_array(ds, de, "sunset", &dsunset) &&
        weather_json_find_array(ds, de, "wind_speed_10m_max", &dwind) &&
        weather_json_find_array(ds, de, "relative_humidity_2m_mean", &dhumidity) &&
        weather_json_find_array(ds, de, "shortwave_radiation_sum", &dshortwave);
    if (!hourly_ok || !daily_ok) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_RESPONSE;
    }

    struct weather_day_solar_t {
        char date[11];
        double gti_wh;
        unsigned valid_hours;
    } daily_solar[TELEMETRY_WEATHER_DAILY_COUNT] = {0};
    size_t daily_solar_count = 0U;

    for (;;) {
        char timestamp[17] = {0};
        weather_read_string(&ht, timestamp, sizeof(timestamp));
        if (timestamp[0] == '\0') break;
        double temp, code, is_day, prob, precip, rain, humidity, cloud, wind, ghi, gti;
        weather_read_number(&htemp, &temp); weather_read_number(&hcode, &code);
        weather_read_number(&hday, &is_day); weather_read_number(&hprob, &prob);
        weather_read_number(&hprecip, &precip); weather_read_number(&hrain, &rain);
        weather_read_number(&hhumidity, &humidity); weather_read_number(&hcloud, &cloud);
        weather_read_number(&hwind, &wind); weather_read_number(&hghi, &ghi);
        weather_read_number(&hgti, &gti);

        /* Keep the complete 31-day local window: 15 days before through
         * today and 15 days after. The chart uses one sample per hour. */
        if (today_day_number != INT32_MIN && timestamp[10] == 'T') {
            char sample_date[11] = {0};
            memcpy(sample_date, timestamp, 10U);
            const int32_t sample_day_number =
                weather_date_day_number(sample_date);
            const int32_t day_offset =
                sample_day_number == INT32_MIN
                    ? INT32_MIN : sample_day_number - today_day_number;
            if (day_offset >= -15 && day_offset <= 15 &&
                timestamp[11] >= '0' && timestamp[11] <= '2' &&
                timestamp[12] >= '0' && timestamp[12] <= '9') {
                const unsigned hour_of_day =
                    (unsigned)(timestamp[11] - '0') * 10U +
                    (unsigned)(timestamp[12] - '0');
                if (hour_of_day < 24U) {
                    const size_t chart_index =
                        (size_t)(day_offset + 15) * 24U + hour_of_day;
                    telemetry_weather_chart_hour_t *chart_hour =
                        &snapshot->chart_hours[chart_index];
                    chart_hour->ghi_w_m2 = weather_to_float(ghi);
                    chart_hour->gti_w_m2 = weather_to_float(gti);
                    chart_hour->temperature_c = weather_to_float(temp);
                    chart_hour->wind_speed_kmh = weather_to_float(wind);
                    chart_hour->relative_humidity_percent =
                        weather_to_float(humidity);
                    chart_hour->precipitation_probability =
                        weather_to_float(prob);
                    chart_hour->precipitation_mm = weather_to_float(precip);
                }
            }
        }

        /* Sum hourly panel-plane irradiance by date, matching the web dashboard. */
        if (timestamp[10] == 'T' && isfinite(gti)) {
            char solar_date[11] = {0};
            memcpy(solar_date, timestamp, 10U);
            size_t solar_index = 0U;
            while (solar_index < daily_solar_count &&
                   strcmp(daily_solar[solar_index].date, solar_date) != 0) {
                ++solar_index;
            }
            if (solar_index == daily_solar_count &&
                daily_solar_count < TELEMETRY_WEATHER_DAILY_COUNT) {
                strlcpy(daily_solar[solar_index].date, solar_date,
                        sizeof(daily_solar[solar_index].date));
                ++daily_solar_count;
            }
            if (solar_index < daily_solar_count) {
                daily_solar[solar_index].gti_wh += gti;
                ++daily_solar[solar_index].valid_hours;
            }
        }

        if (clock_valid && strncmp(timestamp, today, 10) == 0 &&
            timestamp[11] >= '0' && timestamp[11] <= '2' &&
            timestamp[12] >= '0' && timestamp[12] <= '9') {
            unsigned index = (unsigned)(timestamp[11] - '0') * 10U +
                             (unsigned)(timestamp[12] - '0');
            if (index < 24) {
                snapshot->today_ghi_w_m2[index] = weather_to_float(ghi);
                snapshot->today_gti_w_m2[index] = weather_to_float(gti);
                snapshot->today_solar_valid[index] = isfinite(ghi) || isfinite(gti);
            }
        }

        int cmp = clock_valid ? strncmp(timestamp, now_hour, 13) : 1;
        telemetry_weather_hour_t *hour = NULL;
        if (cmp <= 0) {
            hour = &snapshot->current;
            snapshot->current_valid = true;
        } else if (snapshot->hourly_count < TELEMETRY_WEATHER_HOURLY_COUNT) {
            hour = &snapshot->hourly[snapshot->hourly_count++];
        }
        if (hour != NULL) {
            strlcpy(hour->time, timestamp, sizeof(hour->time));
            hour->temperature_c = weather_to_float(temp);
            hour->weather_code = isfinite(code) ? (int16_t)code : -1;
            hour->is_day = isfinite(is_day) && is_day >= 0.5;
            hour->precipitation_probability = weather_to_float(prob);
            hour->precipitation_mm = weather_to_float(precip);
            hour->rain_mm = weather_to_float(rain);
            hour->relative_humidity_percent = weather_to_float(humidity);
            hour->cloud_cover_percent = weather_to_float(cloud);
            hour->wind_speed_kmh = weather_to_float(wind);
            hour->valid = isfinite(temp) || isfinite(code);
        }
    }

    for (size_t i = 0; i < TELEMETRY_WEATHER_DAILY_COUNT; ++i) {
        telemetry_weather_day_t *day = &snapshot->daily[i];
        char date[11] = {0}, sunrise[17] = {0}, sunset[17] = {0};
        weather_read_string(&dt, date, sizeof(date));
        if (date[0] == '\0') break;
        strlcpy(day->date, date, sizeof(day->date));
        double tmax, tmin, precip, prob, code, wind, humidity, shortwave;
        weather_read_number(&dtmax, &tmax); weather_read_number(&dtmin, &tmin);
        weather_read_number(&dprecip, &precip); weather_read_number(&dprob, &prob);
        weather_read_number(&dcode, &code);
        weather_read_number(&dshortwave, &shortwave);
        weather_read_string(&dsunrise, sunrise, sizeof(sunrise));
        weather_read_string(&dsunset, sunset, sizeof(sunset));
        weather_read_number(&dwind, &wind); weather_read_number(&dhumidity, &humidity);
        strlcpy(day->sunrise, sunrise, sizeof(day->sunrise));
        strlcpy(day->sunset, sunset, sizeof(day->sunset));
        day->temperature_max_c = weather_to_float(tmax);
        day->temperature_min_c = weather_to_float(tmin);
        day->precipitation_sum_mm = weather_to_float(precip);
        day->precipitation_probability_max = weather_to_float(prob);
        day->weather_code = isfinite(code) ? (int16_t)code : -1;
        day->wind_speed_max_kmh = weather_to_float(wind);
        day->relative_humidity_mean_percent = weather_to_float(humidity);
        day->ghi_exposure_kwh_m2 = isfinite(shortwave)
            ? (float)(shortwave / 3.6) : NAN;
        day->valid = isfinite(tmax) || isfinite(tmin) || isfinite(code);

        for (size_t solar_index = 0; solar_index < daily_solar_count; ++solar_index) {
            if (strcmp(daily_solar[solar_index].date, date) == 0) {
                if (daily_solar[solar_index].valid_hours >= 20U) {
                    day->gti_exposure_kwh_m2 =
                        (float)(daily_solar[solar_index].gti_wh / 1000.0);
                    day->pv_estimate_kwh = day->gti_exposure_kwh_m2 *
                        ((float)CONFIG_OPEN_METEO_PANEL_RATED_POWER_W / 1000.0f) *
                        ((float)CONFIG_OPEN_METEO_PANEL_PERFORMANCE_RATIO_PERCENT / 100.0f);
                }
                break;
            }
        }
        ++snapshot->daily_count;
    }

    weather_snapshot_set_status(snapshot, now_epoch);
    s_snapshot_cache = *snapshot;
    s_snapshot_cache_valid = true;
    s_snapshot_cache_payload_generation = s_payload_generation;
    strlcpy(s_snapshot_cache_hour, now_hour, sizeof(s_snapshot_cache_hour));

    xSemaphoreGive(s_lock);
    return ESP_OK;
}
