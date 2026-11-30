#include "web_server.h"
#include "web_auth.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "lwip/inet.h"
#include "lwip/sockets.h"
#if defined(CONFIG_DEVICES_ENABLE_SD_CARD) && CONFIG_DEVICES_ENABLE_SD_CARD
#include <dirent.h>
#include <sys/stat.h>
#include "sd_card.h"
#endif

#include "board_config.h"
#include "device_data.h"
#include "wifi_manager.h"

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"

#ifndef CONFIG_WEB_SERVER_PORT
#define CONFIG_WEB_SERVER_PORT 80
#endif

#define WEB_SERVER_TASK_STACK_SIZE 4096
#define WEB_SERVER_TASK_PRIORITY   4

static const char *TAG = "web_server";

static httpd_handle_t s_http_server;
static TaskHandle_t s_service_task;
static SemaphoreHandle_t s_output_mutex;
static esp_event_handler_instance_t s_wifi_event_instance;
static esp_event_handler_instance_t s_ip_event_instance;
static bool s_initialized;
static bool s_requested = true;

static portMUX_TYPE s_status_lock = portMUX_INITIALIZER_UNLOCKED;
static web_server_status_t s_status = {
    .state = WEB_SERVER_STATE_WAITING_FOR_WIFI,
    .port = CONFIG_WEB_SERVER_PORT,
    .gpio_num = BOARD_OPTO_AND_LED,
};

/* Bounded, RAM-only client observations. Entries expire after ten minutes. */
#define WEB_CLIENT_RETENTION_SECONDS 600U
#define WEB_CLIENT_ACTIVE_SECONDS    60U
static web_server_client_t s_clients[WEB_SERVER_CLIENT_LIMIT];
static portMUX_TYPE s_clients_lock = portMUX_INITIALIZER_UNLOCKED;

static const char *client_browser_name(const char *agent)
{
    if (strstr(agent, "Edg/") != NULL) return "Edge";
    if (strstr(agent, "Firefox/") != NULL) return "Firefox";
    if (strstr(agent, "Chrome/") != NULL) return "Chrome";
    if (strstr(agent, "Safari/") != NULL) return "Safari";
    if (strstr(agent, "curl/") != NULL) return "curl";
    if (strstr(agent, "Mozilla/") != NULL) return "Browser";
    return "Unknown";
}

static void track_http_client(httpd_req_t *request)
{
    if (request == NULL) return;

    struct sockaddr_in peer = {0};
    socklen_t peer_length = sizeof(peer);
    if (getpeername(httpd_req_to_sockfd(request), (struct sockaddr *)&peer, &peer_length) != 0 ||
        peer.sin_family != AF_INET) return;

    char ip[WEB_SERVER_CLIENT_IP_LEN] = {0};
    (void)inet_ntoa_r(peer.sin_addr, ip, sizeof(ip));

    char agent[192] = {0};
    (void)httpd_req_get_hdr_value_str(request, "User-Agent", agent, sizeof(agent));
    const char *browser = client_browser_name(agent);
    const char *username = web_auth_peek_username(request);
    const bool authenticated = username != NULL && username[0] != '\0';
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000000LL);

    portENTER_CRITICAL(&s_clients_lock);
    web_server_client_t *slot = NULL;
    for (size_t i = 0; i < WEB_SERVER_CLIENT_LIMIT; ++i) {
        web_server_client_t *entry = &s_clients[i];
        if (entry->ip_address[0] == '\0') {
            if (slot == NULL) slot = entry;
            continue;
        }
        const uint32_t age = now - entry->last_seen_seconds;
        if (age > WEB_CLIENT_RETENTION_SECONDS) {
            memset(entry, 0, sizeof(*entry));
            if (slot == NULL) slot = entry;
            continue;
        }
        if (strcmp(entry->ip_address, ip) == 0 &&
            strcmp(entry->browser, browser) == 0) {
            slot = entry;
            break;
        }
        if (slot == NULL || entry->last_seen_seconds < slot->last_seen_seconds)
            slot = entry;
    }

    if (slot != NULL) {
        const bool same_client = strcmp(slot->ip_address, ip) == 0 &&
                                 strcmp(slot->browser, browser) == 0;
        if (!same_client) memset(slot, 0, sizeof(*slot));
        (void)strlcpy(slot->ip_address, ip, sizeof(slot->ip_address));
        (void)strlcpy(slot->browser, browser, sizeof(slot->browser));
        if (authenticated) {
            (void)strlcpy(slot->username, username, sizeof(slot->username));
            slot->authenticated = true;
        } else {
            slot->username[0] = '\0';
            slot->authenticated = false;
        }
        if (slot->request_count < UINT32_MAX) slot->request_count++;
        slot->last_seen_seconds = now;
        slot->active = true;
    }
    portEXIT_CRITICAL(&s_clients_lock);
}

esp_err_t web_server_get_clients(web_server_client_t *clients, size_t capacity,
                                 size_t *count)
{
    if (count == NULL || (capacity > 0U && clients == NULL))
        return ESP_ERR_INVALID_ARG;

    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000000LL);
    size_t copied = 0U;
    portENTER_CRITICAL(&s_clients_lock);
    for (size_t i = 0; i < WEB_SERVER_CLIENT_LIMIT; ++i) {
        web_server_client_t *entry = &s_clients[i];
        if (entry->ip_address[0] == '\0') continue;
        const uint32_t age = now - entry->last_seen_seconds;
        if (age > WEB_CLIENT_RETENTION_SECONDS) {
            memset(entry, 0, sizeof(*entry));
            continue;
        }
        if (copied < capacity) {
            clients[copied] = *entry;
            clients[copied].last_seen_seconds = age;
            clients[copied].active = age <= WEB_CLIENT_ACTIVE_SECONDS;
            copied++;
        }
    }
    portEXIT_CRITICAL(&s_clients_lock);
    *count = copied;
    return ESP_OK;
}

/* Static browser assets embedded from the project-level website/ directory. */
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");
extern const uint8_t style_css_start[] asm("_binary_style_css_start");
extern const uint8_t style_css_end[] asm("_binary_style_css_end");
extern const uint8_t app_js_start[] asm("_binary_app_js_start");
extern const uint8_t app_js_end[] asm("_binary_app_js_end");

static void status_set(web_server_state_t state,
                       esp_err_t error,
                       const char *ip_address)
{
    portENTER_CRITICAL(&s_status_lock);
    s_status.state = state;
    s_status.last_error = error;
    if (ip_address != NULL) {
        (void)strlcpy(s_status.ip_address, ip_address,
                      sizeof(s_status.ip_address));
    } else {
        s_status.ip_address[0] = '\0';
    }
    portEXIT_CRITICAL(&s_status_lock);
}

static const char *server_state_name(web_server_state_t state)
{
    switch (state) {
    case WEB_SERVER_STATE_STOPPED:
        return "stopped";
    case WEB_SERVER_STATE_WAITING_FOR_WIFI:
        return "waiting";
    case WEB_SERVER_STATE_RUNNING:
        return "running";
    case WEB_SERVER_STATE_ERROR:
        return "error";
    case WEB_SERVER_STATE_DISABLED:
    default:
        return "disabled";
    }
}

esp_err_t web_server_get_status(web_server_status_t *status)
{
    if (status == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    portENTER_CRITICAL(&s_status_lock);
    *status = s_status;
    portEXIT_CRITICAL(&s_status_lock);
    return ESP_OK;
}

esp_err_t web_server_get_auth_status(bool *configured)
{
    if (configured == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    *configured = web_auth_is_configured();
    return ESP_OK;
}

esp_err_t web_server_set_output(bool enabled)
{
    if (!s_initialized || s_output_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(s_output_mutex, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    const esp_err_t error = gpio_set_level(BOARD_OPTO_AND_LED, enabled ? 1 : 0);
    if (error == ESP_OK) {
        portENTER_CRITICAL(&s_status_lock);
        s_status.output_on = enabled;
        portEXIT_CRITICAL(&s_status_lock);
    }

    xSemaphoreGive(s_output_mutex);
    return error;
}

static esp_err_t send_embedded_asset(httpd_req_t *request,
                                      const uint8_t *start,
                                      const uint8_t *end,
                                      const char *content_type,
                                      const char *cache_control)
{
    if (start == NULL || end == NULL || end < start) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Static asset is unavailable.");
    }

    /*
     * ESP-IDF EMBED_TXTFILES appends a NUL terminator before the *_end
     * symbol. It is useful for C-string access, but must not be sent as
     * part of the HTTP asset (it is an invalid trailing token in JavaScript).
     */
    size_t asset_length = (size_t)(end - start);
    if (asset_length > 0U && start[asset_length - 1U] == '\0') {
        asset_length--;
    }

    httpd_resp_set_type(request, content_type);
    httpd_resp_set_hdr(request, "Cache-Control", cache_control);
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(request, "Referrer-Policy", "no-referrer");
    httpd_resp_set_hdr(request, "Content-Security-Policy",
                       "default-src 'self'; style-src 'self'; script-src 'self'; "
                       "img-src 'self' data:; connect-src 'self'; object-src 'none'; "
                       "base-uri 'self'; form-action 'self'; frame-ancestors 'none'");
    return httpd_resp_send(request, (const char *)start,
                           (ssize_t)asset_length);
}

static esp_err_t index_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    return send_embedded_asset(request, index_html_start, index_html_end,
                               "text/html; charset=utf-8", "no-cache");
}

static esp_err_t stylesheet_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    return send_embedded_asset(request, style_css_start, style_css_end,
                               "text/css; charset=utf-8", "no-cache");
}

static esp_err_t javascript_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    return send_embedded_asset(request, app_js_start, app_js_end,
                               "application/javascript; charset=utf-8",
                               "no-cache");
}

static const char *wifi_state_name(wifi_manager_state_t state)
{
    switch (state) {
    case WIFI_MANAGER_STATE_DISABLED: return "disabled";
    case WIFI_MANAGER_STATE_UNINITIALIZED: return "uninitialized";
    case WIFI_MANAGER_STATE_DISCONNECTED: return "disconnected";
    case WIFI_MANAGER_STATE_CONNECTING: return "connecting";
    case WIFI_MANAGER_STATE_OBTAINING_IP: return "obtaining_ip";
    case WIFI_MANAGER_STATE_CONNECTED: return "connected";
    case WIFI_MANAGER_STATE_FAILED: return "failed";
    default: return "unknown";
    }
}

static void json_escape_string(const char *input, char *output, size_t output_size)
{
    size_t written = 0;
    if (output == NULL || output_size == 0) {
        return;
    }

    output[0] = '\0';
    if (input == NULL) {
        return;
    }

    for (const unsigned char *cursor = (const unsigned char *)input;
         *cursor != '\0'; ++cursor) {
        const unsigned char value = *cursor;

        if (value == '"' || value == '\\') {
            if (written + 2 >= output_size) break;
            output[written++] = '\\';
            output[written++] = (char)value;
        } else if (value < 0x20) {
            if (written + 6 >= output_size) break;
            (void)snprintf(output + written, output_size - written,
                           "\\u%04x", (unsigned)value);
            written += 6;
        } else {
            if (written + 1 >= output_size) break;
            output[written++] = (char)value;
        }
    }

    output[written] = '\0';
}

static esp_err_t status_get_handler(httpd_req_t *request)
{
    if (web_auth_require_session(request) != ESP_OK) {
        return ESP_OK;
    }

    web_server_status_t server_status = {0};
    wifi_manager_status_t wifi_status = {0};
    (void)web_server_get_status(&server_status);
    (void)wifi_manager_get_status(&wifi_status);

    char escaped_ssid[(WIFI_MANAGER_SSID_MAX_LEN * 6U) + 1U] = {0};
    char response[384] = {0};
    json_escape_string(wifi_status.ssid, escaped_ssid, sizeof(escaped_ssid));

    (void)snprintf(response, sizeof(response),
                   "{\"output\":%s,\"gpio\":%d,\"server\":\"%s\","
                   "\"port\":%u,\"wifi\":{\"state\":\"%s\","
                   "\"ssid\":\"%s\",\"ip\":\"%s\"}}",
                   server_status.output_on ? "true" : "false",
                   server_status.gpio_num,
                   server_state_name(server_status.state),
                   (unsigned)server_status.port,
                   wifi_state_name(wifi_status.state),
                   escaped_ssid,
                   wifi_status.ip_address);

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    return httpd_resp_sendstr(request, response);
}

static const char *device_status_json_name(device_status_t status)
{
    switch (status) {
    case DEVICE_STATUS_DISABLED: return "disabled";
    case DEVICE_STATUS_UNINITIALIZED: return "uninitialized";
    case DEVICE_STATUS_READY: return "ready";
    case DEVICE_STATUS_UNAVAILABLE: return "unavailable";
    case DEVICE_STATUS_RECOVERING: return "recovering";
    default: return "unknown";
    }
}

static void json_format_float(char *buffer, size_t size,
                              float value, bool valid)
{
    if (valid && isfinite(value)) {
        (void)snprintf(buffer, size, "%.3f", (double)value);
    } else if (size > 0U) {
        (void)snprintf(buffer, size, "null");
    }
}

static void json_format_u32(char *buffer, size_t size,
                            uint32_t value, bool valid)
{
    if (valid) {
        (void)snprintf(buffer, size, "%lu", (unsigned long)value);
    } else if (size > 0U) {
        (void)snprintf(buffer, size, "null");
    }
}

static esp_err_t telemetry_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_session(request) != ESP_OK) {
        return ESP_OK;
    }

    device_data_snapshot_t snapshot = {0};
    const esp_err_t error = device_data_get_snapshot(&snapshot, pdMS_TO_TICKS(20));
    if (error == ESP_ERR_NOT_FOUND) {
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_sendstr(request,
                                  "{\"available\":false,\"reason\":\"no_snapshot\"}");
    }
    if (error != ESP_OK) {
        ESP_LOGW(TAG, "Could not read published sensor snapshot: %s",
                 esp_err_to_name(error));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Sensor snapshot is temporarily unavailable.");
    }

    char rtc_datetime[24] = {0};
    char rtc_datetime_json[28] = "null";
    if (snapshot.rtc_time_valid &&
        strftime(rtc_datetime, sizeof(rtc_datetime), "%Y-%m-%dT%H:%M:%S",
                 &snapshot.date_time) > 0U) {
        (void)snprintf(rtc_datetime_json, sizeof(rtc_datetime_json),
                       "\"%s\"", rtc_datetime);
    }

    char rtc_temperature[20], mcu_temperature[20];
    char ina_bus_voltage[20], ina_shunt_voltage[20], ina_current[20], ina_power[20];
    char pzem004_voltage[20], pzem004_current[20], pzem004_power[20];
    char pzem004_frequency[20], pzem004_factor[20], pzem004_energy[20];
    char pzem017_voltage[20], pzem017_current[20], pzem017_power[20], pzem017_energy[20];

    json_format_float(rtc_temperature, sizeof(rtc_temperature),
                      snapshot.rtc_temperature_c, snapshot.rtc_temperature_valid);
    json_format_float(mcu_temperature, sizeof(mcu_temperature),
                      snapshot.mcu_temperature_c, snapshot.mcu_temperature_valid);
    json_format_float(ina_bus_voltage, sizeof(ina_bus_voltage),
                      snapshot.ina226.bus_voltage_v, snapshot.ina226_valid);
    json_format_float(ina_shunt_voltage, sizeof(ina_shunt_voltage),
                      snapshot.ina226.shunt_voltage_v, snapshot.ina226_valid);
    json_format_float(ina_current, sizeof(ina_current),
                      snapshot.ina226.current_a, snapshot.ina226_valid);
    json_format_float(ina_power, sizeof(ina_power),
                      snapshot.ina226.power_w, snapshot.ina226_valid);
    json_format_float(pzem004_voltage, sizeof(pzem004_voltage),
                      snapshot.pzem004t.voltage_v, snapshot.pzem004t_valid);
    json_format_float(pzem004_current, sizeof(pzem004_current),
                      snapshot.pzem004t.current_a, snapshot.pzem004t_valid);
    json_format_float(pzem004_power, sizeof(pzem004_power),
                      snapshot.pzem004t.active_power_w, snapshot.pzem004t_valid);
    json_format_float(pzem004_frequency, sizeof(pzem004_frequency),
                      snapshot.pzem004t.frequency_hz, snapshot.pzem004t_valid);
    json_format_float(pzem004_factor, sizeof(pzem004_factor),
                      snapshot.pzem004t.power_factor, snapshot.pzem004t_valid);
    json_format_u32(pzem004_energy, sizeof(pzem004_energy),
                    snapshot.pzem004t.energy_wh, snapshot.pzem004t_valid);
    json_format_float(pzem017_voltage, sizeof(pzem017_voltage),
                      snapshot.pzem017.voltage_v, snapshot.pzem017_valid);
    json_format_float(pzem017_current, sizeof(pzem017_current),
                      snapshot.pzem017.current_a, snapshot.pzem017_valid);
    json_format_float(pzem017_power, sizeof(pzem017_power),
                      snapshot.pzem017.power_w, snapshot.pzem017_valid);
    json_format_u32(pzem017_energy, sizeof(pzem017_energy),
                    snapshot.pzem017.energy_wh, snapshot.pzem017_valid);

    const int64_t now_us = esp_timer_get_time();
    const uint64_t sample_age_ms =
        (snapshot.sampled_at_us > 0 && now_us >= snapshot.sampled_at_us)
            ? (uint64_t)(now_us - snapshot.sampled_at_us) / 1000ULL
            : 0ULL;
    const bool rtc_valid = snapshot.rtc_time_valid || snapshot.rtc_temperature_valid;
    const char *rtc_error = esp_err_to_name(snapshot.rtc_last_error);
    const char *mcu_error = esp_err_to_name(snapshot.mcu_temperature_last_error);
    const char *ina_error = esp_err_to_name(snapshot.ina226_last_error);
    const char *pzem004_error = esp_err_to_name(snapshot.pzem004t_last_error);
    const char *pzem017_error = esp_err_to_name(snapshot.pzem017_last_error);

    char response[2048] = {0};
    const int length = snprintf(
        response, sizeof(response),
        "{\"available\":true,\"sequence\":%lu,\"sampled_at_us\":%lld,\"sample_age_ms\":%llu,"
        "\"rtc\":{\"status\":\"%s\",\"valid\":%s,\"time_valid\":%s,\"datetime\":%s,"
        "\"temperature_valid\":%s,\"temperature_c\":%s,\"last_error\":\"%s\",\"last_error_code\":%d,"
        "\"init_attempts\":%lu,\"consecutive_failures\":%lu},"
        "\"mcu_temperature\":{\"status\":\"%s\",\"valid\":%s,\"temperature_c\":%s,\"last_error\":\"%s\",\"last_error_code\":%d},"
        "\"ina226\":{\"status\":\"%s\",\"valid\":%s,\"bus_voltage_v\":%s,\"shunt_voltage_v\":%s,"
        "\"current_a\":%s,\"power_w\":%s,\"last_error\":\"%s\",\"last_error_code\":%d,"
        "\"init_attempts\":%lu,\"consecutive_failures\":%lu},"
        "\"pzem004t\":{\"status\":\"%s\",\"valid\":%s,\"voltage_v\":%s,\"current_a\":%s,"
        "\"active_power_w\":%s,\"energy_wh\":%s,\"frequency_hz\":%s,\"power_factor\":%s,"
        "\"alarm\":%s,\"last_error\":\"%s\",\"last_error_code\":%d,"
        "\"init_attempts\":%lu,\"consecutive_failures\":%lu},"
        "\"pzem017\":{\"status\":\"%s\",\"valid\":%s,\"voltage_v\":%s,\"current_a\":%s,"
        "\"power_w\":%s,\"energy_wh\":%s,\"high_voltage_alarm\":%s,\"low_voltage_alarm\":%s,"
        "\"last_error\":\"%s\",\"last_error_code\":%d,\"init_attempts\":%lu,\"consecutive_failures\":%lu}}",
        (unsigned long)snapshot.sequence,
        (long long)snapshot.sampled_at_us,
        (unsigned long long)sample_age_ms,
        device_status_json_name(snapshot.rtc_status), rtc_valid ? "true" : "false",
        snapshot.rtc_time_valid ? "true" : "false", rtc_datetime_json,
        snapshot.rtc_temperature_valid ? "true" : "false", rtc_temperature,
        rtc_error, (int)snapshot.rtc_last_error,
        (unsigned long)snapshot.rtc_init_attempts,
        (unsigned long)snapshot.rtc_consecutive_failures,
        snapshot.mcu_temperature_valid ? "ready" :
            (snapshot.mcu_temperature_last_error == ESP_ERR_NOT_SUPPORTED ? "disabled" : "unavailable"),
        snapshot.mcu_temperature_valid ? "true" : "false", mcu_temperature,
        mcu_error, (int)snapshot.mcu_temperature_last_error,
        device_status_json_name(snapshot.ina226_status),
        snapshot.ina226_valid ? "true" : "false", ina_bus_voltage, ina_shunt_voltage,
        ina_current, ina_power, ina_error, (int)snapshot.ina226_last_error,
        (unsigned long)snapshot.ina226_init_attempts,
        (unsigned long)snapshot.ina226_consecutive_failures,
        device_status_json_name(snapshot.pzem004t_status),
        snapshot.pzem004t_valid ? "true" : "false", pzem004_voltage, pzem004_current,
        pzem004_power, pzem004_energy, pzem004_frequency, pzem004_factor,
        snapshot.pzem004t.alarm ? "true" : "false", pzem004_error,
        (int)snapshot.pzem004t_last_error,
        (unsigned long)snapshot.pzem004t_init_attempts,
        (unsigned long)snapshot.pzem004t_consecutive_failures,
        device_status_json_name(snapshot.pzem017_status),
        snapshot.pzem017_valid ? "true" : "false", pzem017_voltage, pzem017_current,
        pzem017_power, pzem017_energy,
        snapshot.pzem017.high_voltage_alarm ? "true" : "false",
        snapshot.pzem017.low_voltage_alarm ? "true" : "false",
        pzem017_error, (int)snapshot.pzem017_last_error,
        (unsigned long)snapshot.pzem017_init_attempts,
        (unsigned long)snapshot.pzem017_consecutive_failures);

    if (length < 0 || (size_t)length >= sizeof(response)) {
        ESP_LOGE(TAG, "Sensor telemetry JSON exceeded response buffer");
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Sensor telemetry response is too large.");
    }

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    return httpd_resp_send(request, response, length);
}


#define WEB_SERVER_FILE_LIST_LIMIT 64U

#if defined(CONFIG_DEVICES_ENABLE_SD_CARD) && CONFIG_DEVICES_ENABLE_SD_CARD
static bool sd_relative_path_is_safe(const char *path)
{
    if (path == NULL || path[0] == '/') {
        return false;
    }

    const size_t length = strlen(path);
    if (length >= 128U) {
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
            value == '|' || value < 0x20U || value == 0x7fU) {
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

static esp_err_t files_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_session(request) != ESP_OK) {
        return ESP_OK;
    }

#if defined(CONFIG_DEVICES_ENABLE_SD_CARD) && CONFIG_DEVICES_ENABLE_SD_CARD
    if (!sd_card_is_mounted()) {
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_sendstr(request,
                                  "{\"available\":false,\"reason\":\"not_mounted\"}");
    }

    char relative_path[128] = {0};
    const size_t query_length = httpd_req_get_url_query_len(request);
    if (query_length > 0U) {
        char query[400] = {0};
        if (query_length >= sizeof(query) ||
            httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK) {
            return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                       "Invalid file-list query.");
        }
        if (httpd_query_key_value(query, "path", relative_path,
                                  sizeof(relative_path)) != ESP_OK) {
            relative_path[0] = '\0';
        }
    }

    if (!sd_relative_path_is_safe(relative_path)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "The requested path is not a safe relative SD-card path.");
    }

    char directory_path[160] = {0};
    const int directory_length = snprintf(
        directory_path, sizeof(directory_path), "/sdcard%s%s",
        relative_path[0] == '\0' ? "" : "/", relative_path);
    if (directory_length < 0 ||
        (size_t)directory_length >= sizeof(directory_path)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "The requested path is too long.");
    }

    DIR *directory = opendir(directory_path);
    if (directory == NULL) {
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
                                   "The requested directory was not found.");
    }

    char display_path[130] = {0};
    char escaped_path[130U * 6U + 1U] = {0};
    (void)snprintf(display_path, sizeof(display_path), "/%s", relative_path);
    json_escape_string(display_path, escaped_path, sizeof(escaped_path));

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");

    char response_header[900] = {0};
    const int header_length = snprintf(
        response_header, sizeof(response_header),
        "{\"available\":true,\"path\":\"%s\",\"items\":[", escaped_path);
    if (header_length < 0 || (size_t)header_length >= sizeof(response_header)) {
        closedir(directory);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not build the directory response.");
    }

    esp_err_t error = httpd_resp_send_chunk(request, response_header, header_length);
    size_t count = 0U;
    while (error == ESP_OK && count < WEB_SERVER_FILE_LIST_LIMIT) {
        struct dirent *entry = readdir(directory);
        if (entry == NULL) {
            break;
        }
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        char full_path[416] = {0};
        const int path_length = snprintf(
            full_path, sizeof(full_path), "%s/%s",
            directory_path, entry->d_name);
        if (path_length < 0 || (size_t)path_length >= sizeof(full_path)) {
            continue;
        }

        struct stat info = {0};
        if (stat(full_path, &info) != 0) {
            continue;
        }

        char escaped_name[256U * 6U + 1U] = {0};
        char item_json[1800] = {0};
        json_escape_string(entry->d_name, escaped_name, sizeof(escaped_name));
        const bool is_directory = S_ISDIR(info.st_mode);
        const int item_length = snprintf(
            item_json, sizeof(item_json),
            "%s{\"name\":\"%s\",\"type\":\"%s\",\"size_bytes\":%llu}",
            count == 0U ? "" : ",", escaped_name,
            is_directory ? "directory" : "file",
            is_directory ? 0ULL : (unsigned long long)info.st_size);
        if (item_length < 0 || (size_t)item_length >= sizeof(item_json)) {
            continue;
        }

        error = httpd_resp_send_chunk(request, item_json, item_length);
        if (error == ESP_OK) {
            count++;
        }
    }

    bool truncated = false;
    if (error == ESP_OK && count == WEB_SERVER_FILE_LIST_LIMIT) {
        struct dirent *entry;
        while ((entry = readdir(directory)) != NULL) {
            if (strcmp(entry->d_name, ".") != 0 &&
                strcmp(entry->d_name, "..") != 0) {
                truncated = true;
                break;
            }
        }
    }
    closedir(directory);

    if (error == ESP_OK) {
        char closing[96];
        const int closing_length = snprintf(
            closing, sizeof(closing),
            "],\"count\":%u,\"truncated\":%s}",
            (unsigned)count, truncated ? "true" : "false");
        error = (closing_length > 0 && (size_t)closing_length < sizeof(closing))
                    ? httpd_resp_send_chunk(request, closing, closing_length)
                    : ESP_FAIL;
    }
    if (error == ESP_OK) {
        error = httpd_resp_send_chunk(request, NULL, 0);
    }
    return error;
#else
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request,
                              "{\"available\":false,\"reason\":\"disabled\"}");
#endif
}

static esp_err_t output_post_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_session(request) != ESP_OK) {
        return ESP_OK;
    }
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }
    if (request->content_len != 1) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "Send one ASCII character: 1 or 0.");
    }

    char value = '\0';
    const int received = httpd_req_recv(request, &value, 1);
    if (received != 1 || (value != '1' && value != '0')) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "Invalid output value.");
    }

    const esp_err_t error = web_server_set_output(value == '1');
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not change board output: %s",
                 esp_err_to_name(error));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "GPIO update failed.");
    }

    return status_get_handler(request);
}

static esp_err_t status_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    return status_get_handler(request);
}

static esp_err_t auth_status_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    return web_auth_status_handler(request);
}

static esp_err_t auth_setup_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    return web_auth_setup_handler(request);
}

static esp_err_t auth_login_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    return web_auth_login_handler(request);
}

static esp_err_t auth_logout_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    const esp_err_t result = web_auth_logout_handler(request);
    track_http_client(request);
    return result;
}

static esp_err_t clients_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_session(request) != ESP_OK) return ESP_OK;

    web_server_client_t clients[WEB_SERVER_CLIENT_LIMIT] = {0};
    size_t count = 0U;
    if (web_server_get_clients(clients, WEB_SERVER_CLIENT_LIMIT, &count) != ESP_OK)
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not read client list.");

    char response[1800] = {0};
    const char quote = '"';
    size_t used = (size_t)snprintf(response, sizeof(response),
        "{%ccount%c:%u,%cclients%c:[", quote, quote, (unsigned)count,
        quote, quote);
    for (size_t i = 0; i < count && used < sizeof(response); ++i) {
        const web_server_client_t *client = &clients[i];
        const int written = snprintf(
            response + used, sizeof(response) - used,
            "%s{%cip%c:%c%s%c,%cbrowser%c:%c%s%c,%cusername%c:%c%s%c,"
            "%cauthenticated%c:%s,%cactive%c:%s,%crequests%c:%lu,"
            "%clast_seen_seconds%c:%lu}",
            i == 0U ? "" : ",",
            quote, quote, quote, client->ip_address, quote,
            quote, quote, quote, client->browser, quote,
            quote, quote, quote, client->username, quote,
            quote, quote, client->authenticated ? "true" : "false",
            quote, quote, client->active ? "true" : "false",
            quote, quote, (unsigned long)client->request_count,
            quote, quote, (unsigned long)client->last_seen_seconds);
        if (written < 0 || (size_t)written >= sizeof(response) - used) break;
        used += (size_t)written;
    }
    if (used + 3U >= sizeof(response))
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Client list response exceeded its buffer.");
    memcpy(response + used, "]}", 3U);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    return httpd_resp_sendstr(request, response);
}

static esp_err_t http_server_start(void)
{
    if (s_http_server != NULL) {
        return ESP_OK;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = CONFIG_WEB_SERVER_PORT;
    config.stack_size = 6144;
    config.max_uri_handlers = 12;
    config.lru_purge_enable = true;
    /* Preserve scarce internal RAM for Wi-Fi/PHY while HTTPD runs. */
    config.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

    httpd_handle_t server = NULL;
    esp_err_t error = httpd_start(&server, &config);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "HTTP listener could not start: %s",
                 esp_err_to_name(error));
        return error;
    }

    static const httpd_uri_t index_uri = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = index_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t stylesheet_uri = {
        .uri = "/css/style.css",
        .method = HTTP_GET,
        .handler = stylesheet_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t javascript_uri = {
        .uri = "/js/app.js",
        .method = HTTP_GET,
        .handler = javascript_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t auth_status_uri = {
        .uri = "/api/auth/status",
        .method = HTTP_GET,
        .handler = auth_status_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t auth_setup_uri = {
        .uri = "/api/auth/setup",
        .method = HTTP_POST,
        .handler = auth_setup_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t auth_login_uri = {
        .uri = "/api/auth/login",
        .method = HTTP_POST,
        .handler = auth_login_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t auth_logout_uri = {
        .uri = "/api/auth/logout",
        .method = HTTP_POST,
        .handler = auth_logout_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t status_uri = {
        .uri = "/api/status",
        .method = HTTP_GET,
        .handler = status_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t telemetry_uri = {
        .uri = "/api/telemetry",
        .method = HTTP_GET,
        .handler = telemetry_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t files_uri = {
        .uri = "/api/files",
        .method = HTTP_GET,
        .handler = files_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t output_uri = {
        .uri = "/api/output",
        .method = HTTP_POST,
        .handler = output_post_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t clients_uri = {
        .uri = "/api/clients",
        .method = HTTP_GET,
        .handler = clients_get_handler,
        .user_ctx = NULL,
    };

    error = httpd_register_uri_handler(server, &index_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &stylesheet_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &javascript_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_status_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_setup_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_login_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_logout_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &status_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &telemetry_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &files_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &output_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &clients_uri);

    if (error != ESP_OK) {
        (void)httpd_stop(server);
        return error;
    }

    s_http_server = server;
    ESP_LOGI(TAG, "HTTP server listening on port %u",
             (unsigned)CONFIG_WEB_SERVER_PORT);
    return ESP_OK;
}

static esp_err_t http_server_stop(void)
{
    if (s_http_server == NULL) {
        return ESP_OK;
    }

    const esp_err_t error = httpd_stop(s_http_server);
    if (error == ESP_OK) {
        s_http_server = NULL;
        ESP_LOGI(TAG, "HTTP server stopped");
    }
    return error;
}

static bool server_requested(void)
{
    bool requested;
    portENTER_CRITICAL(&s_status_lock);
    requested = s_requested;
    portEXIT_CRITICAL(&s_status_lock);
    return requested;
}

static void web_server_service_task(void *arg)
{
    (void)arg;

    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        wifi_manager_status_t wifi_status = {0};
        wifi_manager_ap_info_t ap_info = {0};
        const esp_err_t wifi_error = wifi_manager_get_status(&wifi_status);
        const esp_err_t ap_error = wifi_manager_get_ap_info(&ap_info);
        const bool requested = server_requested();
        const bool sta_has_ip =
            wifi_error == ESP_OK &&
            wifi_status.state == WIFI_MANAGER_STATE_CONNECTED &&
            wifi_status.ip_address[0] != '\0';
        const bool recovery_ap_has_ip =
            ap_error == ESP_OK && ap_info.active &&
            ap_info.ip_address[0] != '\0';
        const bool listener_has_ip = sta_has_ip || recovery_ap_has_ip;
        const char *listener_ip = sta_has_ip
            ? wifi_status.ip_address
            : (recovery_ap_has_ip ? ap_info.ip_address : NULL);

        if (!requested) {
            const esp_err_t stop_error = http_server_stop();
            status_set(stop_error == ESP_OK ? WEB_SERVER_STATE_STOPPED
                                            : WEB_SERVER_STATE_ERROR,
                       stop_error, NULL);
            continue;
        }

        if (!listener_has_ip) {
            const esp_err_t stop_error = http_server_stop();
            const esp_err_t state_error =
                (stop_error != ESP_OK) ? stop_error : wifi_error;
            status_set(stop_error == ESP_OK ? WEB_SERVER_STATE_WAITING_FOR_WIFI
                                            : WEB_SERVER_STATE_ERROR,
                       state_error, NULL);
            continue;
        }

        const bool server_was_running = s_http_server != NULL;
        esp_err_t start_error = http_server_start();
        if (start_error == ESP_OK) {
            status_set(WEB_SERVER_STATE_RUNNING, ESP_OK, listener_ip);
            if (!server_was_running) {
                ESP_LOGI(TAG, "Open the device UI at http://%s:%u",
                         listener_ip, (unsigned)CONFIG_WEB_SERVER_PORT);
            }
        } else {
            ESP_LOGE(TAG, "Could not start HTTP server: %s",
                     esp_err_to_name(start_error));
            status_set(WEB_SERVER_STATE_ERROR, start_error, listener_ip);
        }
    }
}

static void wifi_event_notify_handler(void *arg,
                                      esp_event_base_t event_base,
                                      int32_t event_id,
                                      void *event_data)
{
    (void)arg;
    (void)event_base;
    (void)event_id;
    (void)event_data;

    if (s_service_task != NULL) {
        xTaskNotifyGive(s_service_task);
    }
}

static esp_err_t web_server_prepare(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    const gpio_config_t output_config = {
        .pin_bit_mask = (1ULL << BOARD_OPTO_AND_LED),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t error = gpio_config(&output_config);
    if (error != ESP_OK) {
        status_set(WEB_SERVER_STATE_ERROR, error, NULL);
        return error;
    }

    error = gpio_set_level(BOARD_OPTO_AND_LED, 0);
    if (error != ESP_OK) {
        status_set(WEB_SERVER_STATE_ERROR, error, NULL);
        return error;
    }

    s_output_mutex = xSemaphoreCreateMutex();
    if (s_output_mutex == NULL) {
        status_set(WEB_SERVER_STATE_ERROR, ESP_ERR_NO_MEM, NULL);
        return ESP_ERR_NO_MEM;
    }

    error = web_auth_init();
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Authentication storage initialization failed: %s",
                 esp_err_to_name(error));
        vSemaphoreDelete(s_output_mutex);
        s_output_mutex = NULL;
        status_set(WEB_SERVER_STATE_ERROR, error, NULL);
        return error;
    }

    ESP_LOGI(TAG, "Administrator account %s",
             web_auth_is_configured() ? "is configured" : "requires first-time setup");

    portENTER_CRITICAL(&s_status_lock);
    s_status.output_on = false;
    s_status.state = WEB_SERVER_STATE_WAITING_FOR_WIFI;
    s_status.last_error = ESP_OK;
    s_status.port = CONFIG_WEB_SERVER_PORT;
    s_status.gpio_num = BOARD_OPTO_AND_LED;
    s_status.ip_address[0] = '\0';
    s_requested = true;
    portEXIT_CRITICAL(&s_status_lock);

    return ESP_OK;
}

esp_err_t web_server_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    esp_err_t error = web_server_prepare();
    if (error != ESP_OK) {
        return error;
    }

    /* Keep the supervisor stack out of scarce internal RAM while HTTPD and
     * the Wi-Fi driver are active. Its TCB remains in internal RAM. */
    error = xTaskCreatePinnedToCoreWithCaps(
                web_server_service_task, "web_server",
                WEB_SERVER_TASK_STACK_SIZE, NULL,
                WEB_SERVER_TASK_PRIORITY, &s_service_task,
                tskNO_AFFINITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS
                ? ESP_OK : ESP_ERR_NO_MEM;
    if (error != ESP_OK) {
        vSemaphoreDelete(s_output_mutex);
        s_output_mutex = NULL;
        status_set(WEB_SERVER_STATE_ERROR, error, NULL);
        return error;
    }

    error = esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_notify_handler, NULL,
        &s_wifi_event_instance);
    if (error != ESP_OK) {
        vTaskDelete(s_service_task);
        s_service_task = NULL;
        vSemaphoreDelete(s_output_mutex);
        s_output_mutex = NULL;
        status_set(WEB_SERVER_STATE_ERROR, error, NULL);
        return error;
    }

    error = esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_notify_handler, NULL,
        &s_ip_event_instance);
    if (error != ESP_OK) {
        (void)esp_event_handler_instance_unregister(
            WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_event_instance);
        vTaskDelete(s_service_task);
        s_service_task = NULL;
        vSemaphoreDelete(s_output_mutex);
        s_output_mutex = NULL;
        status_set(WEB_SERVER_STATE_ERROR, error, NULL);
        return error;
    }

    s_initialized = true;
    xTaskNotifyGive(s_service_task);
    ESP_LOGI(TAG, "Web server initialized; waiting for a STA or recovery-AP address");
    return ESP_OK;
}

esp_err_t web_server_start(void)
{
    if (!s_initialized || s_service_task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    portENTER_CRITICAL(&s_status_lock);
    s_requested = true;
    portEXIT_CRITICAL(&s_status_lock);
    xTaskNotifyGive(s_service_task);
    return ESP_OK;
}

esp_err_t web_server_stop(void)
{
    if (!s_initialized || s_service_task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    portENTER_CRITICAL(&s_status_lock);
    s_requested = false;
    portEXIT_CRITICAL(&s_status_lock);
    xTaskNotifyGive(s_service_task);
    return ESP_OK;
}
