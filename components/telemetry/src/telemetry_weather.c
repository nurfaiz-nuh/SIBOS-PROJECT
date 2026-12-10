#include "telemetry_weather.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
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
#define WEATHER_MIN_VALID_TIME_EPOCH  1735689600LL /* 2025-01-01 UTC */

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

static void *weather_alloc(size_t size)
{
    void *memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == NULL) {
        memory = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return memory;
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
        "&past_days=7&forecast_days=8&timezone=%s"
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
    if (response.length < 2U || output[0] != '{' ||
        strstr(output, "\"daily\"") == NULL ||
        strstr(output, "\"hourly\"") == NULL ||
        strstr(output, "\"global_tilted_irradiance\"") == NULL ||
        strstr(output, "\"time\"") == NULL) {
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

    uint32_t next_interval_ms = refresh_ms;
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
                s_available = true;
                s_last_success_us = esp_timer_get_time();
                s_last_error[0] = '\0';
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
    status->has_success = s_last_success_us > 0;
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
        s_last_success_us = 0;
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
                         s_available ? (s_last_error[0] != '\0' ? "stale" : "ready") :
                         s_last_error[0] != '\0' ? "error" : "queued";
    const int64_t now_us = esp_timer_get_time();
    const uint64_t age_s = (s_last_success_us > 0 && now_us >= s_last_success_us)
        ? (uint64_t)(now_us - s_last_success_us) / 1000000ULL : 0ULL;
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
            "\"timezone\":%s,\"updated_ago_s\":%llu,\"last_error\":%s%s%s,"
            "\"source\":\"Open-Meteo\","
            "\"solar_config\":{\"panel_rated_power_wp\":%d,"
            "\"panel_tilt_deg\":%d,\"panel_azimuth_deg\":%d,"
            "\"performance_ratio_percent\":%d,"
            "\"panel_direction\":\"South\",\"mounting\":\"fixed\"},"
            "\"data\":%s}",
            s_fetching ? "true" : "false", status, latitude, longitude,
            timezone, (unsigned long long)age_s, error_prefix, error_text,
            error_suffix, CONFIG_OPEN_METEO_PANEL_RATED_POWER_W,
            CONFIG_OPEN_METEO_PANEL_TILT_DEGREES,
            CONFIG_OPEN_METEO_PANEL_AZIMUTH_DEGREES,
            CONFIG_OPEN_METEO_PANEL_PERFORMANCE_RATIO_PERCENT, s_payload);
    } else {
        written = snprintf(buffer, capacity,
            "{\"available\":false,\"configured\":%s,\"fetching\":%s,"
            "\"status\":\"%s\",\"latitude\":%s,\"longitude\":%s,"
            "\"timezone\":%s,\"updated_ago_s\":null,\"last_error\":%s%s%s,"
            "\"source\":\"Open-Meteo\","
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
