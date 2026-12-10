#include "web_weather.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "telemetry_weather.h"
#include "web_auth.h"

static const char *TAG = "web_weather";

static esp_err_t weather_send_error(httpd_req_t *request,
                                   const char *status,
                                   const char *reason)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    char body[128];
    const int length = snprintf(body, sizeof(body),
                                "{\"accepted\":false,\"error\":\"%s\"}",
                                reason);
    if (length < 0 || (size_t)length >= sizeof(body)) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not format weather API error.");
    }
    return httpd_resp_send(request, body, length);
}

static esp_err_t weather_send_accepted(httpd_req_t *request)
{
    httpd_resp_set_status(request, "202 Accepted");
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request,
                              "{\"accepted\":true,\"status\":\"queued\"}");
}

static esp_err_t weather_get_handler(httpd_req_t *request)
{
    if (web_auth_require_session(request) != ESP_OK) return ESP_OK;

    char *response = heap_caps_malloc(TELEMETRY_WEATHER_RESPONSE_MAX,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (response == NULL) {
        response = heap_caps_malloc(TELEMETRY_WEATHER_RESPONSE_MAX,
                                    MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (response == NULL) {
        return weather_send_error(request, "500 Internal Server Error",
                                  "out_of_memory");
    }

    size_t length = 0U;
    const esp_err_t error = telemetry_weather_format_json(
        response, TELEMETRY_WEATHER_RESPONSE_MAX, &length);
    if (error != ESP_OK) {
        heap_caps_free(response);
        return weather_send_error(request, "503 Service Unavailable",
                                  esp_err_to_name(error));
    }

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    const esp_err_t send_error = httpd_resp_send(request, response,
                                                  (ssize_t)length);
    heap_caps_free(response);
    return send_error;
}

static bool query_decode_value(const char *query, const char *key,
                               char *output, size_t capacity)
{
    char encoded[TELEMETRY_WEATHER_TIMEZONE_MAX * 3U + 8U] = {0};
    if (httpd_query_key_value(query, key, encoded, sizeof(encoded)) != ESP_OK) {
        return false;
    }

    size_t used = 0U;
    for (size_t index = 0U; encoded[index] != '\0'; ++index) {
        unsigned char value = (unsigned char)encoded[index];
        if (value == '+') {
            value = ' ';
        } else if (value == '%') {
            const char high_char = encoded[index + 1U];
            const char low_char = encoded[index + 2U];
            if (high_char == '\0' || low_char == '\0') return false;
            const int high = (high_char >= '0' && high_char <= '9')
                ? high_char - '0'
                : (high_char >= 'A' && high_char <= 'F')
                    ? high_char - 'A' + 10
                    : (high_char >= 'a' && high_char <= 'f')
                        ? high_char - 'a' + 10 : -1;
            const int low = (low_char >= '0' && low_char <= '9')
                ? low_char - '0'
                : (low_char >= 'A' && low_char <= 'F')
                    ? low_char - 'A' + 10
                    : (low_char >= 'a' && low_char <= 'f')
                        ? low_char - 'a' + 10 : -1;
            if (high < 0 || low < 0) return false;
            value = (unsigned char)((high << 4) | low);
            index += 2U;
        }
        if (value == 0U || used + 1U >= capacity) return false;
        output[used++] = (char)value;
    }
    output[used] = '\0';
    return used > 0U;
}

static bool query_parse_double(const char *query, const char *key,
                               double *value)
{
    char text[32] = {0};
    if (httpd_query_key_value(query, key, text, sizeof(text)) != ESP_OK) {
        return false;
    }
    errno = 0;
    char *end = NULL;
    const double parsed = strtod(text, &end);
    if (errno != 0 || end == text || end == NULL || *end != '\0' ||
        !isfinite(parsed)) {
        return false;
    }
    *value = parsed;
    return true;
}

static esp_err_t weather_location_post_handler(httpd_req_t *request)
{
    if (web_auth_require_session(request) != ESP_OK) return ESP_OK;
    if (!web_auth_origin_is_same_site(request)) {
        return weather_send_error(request, "403 Forbidden",
                                  "same_origin_required");
    }
    if (request->content_len != 0) {
        return weather_send_error(request, "400 Bad Request",
                                  "unexpected_request_body");
    }

    char query[256] = {0};
    const size_t query_length = httpd_req_get_url_query_len(request);
    if (query_length == 0U || query_length >= sizeof(query) ||
        httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK) {
        return weather_send_error(request, "400 Bad Request", "invalid_query");
    }

    double latitude = 0.0;
    double longitude = 0.0;
    char timezone[TELEMETRY_WEATHER_TIMEZONE_MAX + 1U] = {0};
    if (!query_parse_double(query, "latitude", &latitude) ||
        !query_parse_double(query, "longitude", &longitude) ||
        !query_decode_value(query, "timezone", timezone, sizeof(timezone))) {
        return weather_send_error(request, "400 Bad Request",
                                  "latitude_longitude_timezone_required");
    }

    const esp_err_t error = telemetry_weather_set_location(
        latitude, longitude, timezone);
    if (error != ESP_OK) {
        return weather_send_error(request, "400 Bad Request",
                                  "invalid_weather_location");
    }
    return weather_send_accepted(request);
}

static esp_err_t weather_refresh_post_handler(httpd_req_t *request)
{
    if (web_auth_require_session(request) != ESP_OK) return ESP_OK;
    if (!web_auth_origin_is_same_site(request)) {
        return weather_send_error(request, "403 Forbidden",
                                  "same_origin_required");
    }
    if (request->content_len != 0) {
        return weather_send_error(request, "400 Bad Request",
                                  "unexpected_request_body");
    }

    const esp_err_t error = telemetry_weather_request_refresh();
    if (error == ESP_ERR_NOT_FOUND) {
        return weather_send_error(request, "409 Conflict",
                                  "location_not_configured");
    }
    if (error != ESP_OK) {
        return weather_send_error(request, "503 Service Unavailable",
                                  "weather_worker_unavailable");
    }
    return weather_send_accepted(request);
}

esp_err_t web_weather_register(httpd_handle_t server)
{
    if (server == NULL) return ESP_ERR_INVALID_ARG;

    const esp_err_t start_error = telemetry_weather_start();
    if (start_error != ESP_OK) {
        ESP_LOGW(TAG, "Weather worker unavailable: %s",
                 esp_err_to_name(start_error));
    }

    static const httpd_uri_t weather_uri = {
        .uri = "/api/weather",
        .method = HTTP_GET,
        .handler = weather_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t weather_location_uri = {
        .uri = "/api/weather/location",
        .method = HTTP_POST,
        .handler = weather_location_post_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t weather_refresh_uri = {
        .uri = "/api/weather/refresh",
        .method = HTTP_POST,
        .handler = weather_refresh_post_handler,
        .user_ctx = NULL,
    };

    esp_err_t error = httpd_register_uri_handler(server, &weather_uri);
    if (error == ESP_OK) {
        error = httpd_register_uri_handler(server, &weather_location_uri);
    }
    if (error == ESP_OK) {
        error = httpd_register_uri_handler(server, &weather_refresh_uri);
    }
    return error;
}
