#include "web_server.h"
#include "web_auth.h"
#include "web_ota.h"
#include "web_flash_files.h"
#if defined(CONFIG_OPEN_METEO_WEATHER_ENABLE) && CONFIG_OPEN_METEO_WEATHER_ENABLE
#include "web_weather.h"
#endif

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "project_config.h"
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "sd_card.h"
#endif

#include "board_config.h"
#include "battery_profiles.h"
#include "control_manager.h"
#include "device_data.h"
#include "telemetry_history.h"
#include "storage_manager.h"
#include "wifi_manager.h"
#include "terminal_command.h"
#include "terminal_log.h"

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "sys_mon.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"


#define WEB_SERVER_TASK_STACK_SIZE 4096
#define WEB_SERVER_TASK_PRIORITY   4

static const char *TAG = "web_server";

static httpd_handle_t s_http_server;
static TaskHandle_t s_service_task;
static esp_event_handler_instance_t s_wifi_event_instance;
static esp_event_handler_instance_t s_ip_event_instance;
static bool s_initialized;
static bool s_requested = true;

static portMUX_TYPE s_status_lock = portMUX_INITIALIZER_UNLOCKED;
static web_server_status_t s_status = {
    .state = WEB_SERVER_STATE_WAITING_FOR_WIFI,
    .port = SIBOS_CFG_WEB_SERVER_PORT,
    .gpio_num = BOARD_OPTO_AND_LED,
    .output_source = "boot",
};

/* Bounded, RAM-only client observations. Visitor rows age out sooner than
 * authenticated rows once the login page stops its visible-tab heartbeat. */
#define WEB_CLIENT_AUTH_RETENTION_SECONDS    600U
#define WEB_CLIENT_VISITOR_RETENTION_SECONDS 180U
#define WEB_CLIENT_ACTIVE_SECONDS             60U
#define WEB_VISITOR_NUDGE_POLL_MIN_INTERVAL_MS 3000U
static web_server_client_t s_clients[WEB_SERVER_CLIENT_LIMIT];
static uint32_t s_next_visitor_id = 1U;
static portMUX_TYPE s_clients_lock = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE s_admin_action_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_admin_action_pending;
static bool s_admin_action_result_ready;
static web_server_admin_action_result_t s_admin_action_result;

/*
 * Large, short-lived HTTP formatting buffers belong in PSRAM. Keep a safe
 * internal-RAM fallback for builds without usable external RAM or when it is
 * exhausted. The HTTPD task stack itself remains in internal SRAM.
 */
static void *web_server_alloc_buffer(size_t size)
{
    if (size == 0U) {
        return NULL;
    }

    void *buffer = heap_caps_calloc(1U, size,
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buffer == NULL) {
        buffer = heap_caps_calloc(1U, size,
                                  MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return buffer;
}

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

/* Authenticated observations are keyed by the actual server-side session,
 * not only by IP/browser/account. Visitors retain the monitor's existing
 * IP/browser grouping and receive a temporary row ID for notification. */
static bool client_identity_matches(const web_server_client_t *entry,
                                    const char *ip,
                                    const char *browser,
                                    bool authenticated,
                                    uint32_t session_id)
{
    if (entry->authenticated != authenticated) return false;
    if (authenticated) {
        return session_id != 0U && entry->session_id == session_id;
    }
    return strcmp(entry->ip_address, ip) == 0 &&
           strcmp(entry->browser, browser) == 0;
}

/* Called with s_clients_lock held. Zero is reserved for authenticated or
 * unavailable identities; avoid reusing an ID that is still present. */
static uint32_t allocate_visitor_id_locked(void)
{
    for (size_t attempt = 0U; attempt <= WEB_SERVER_CLIENT_LIMIT; ++attempt) {
        uint32_t candidate = s_next_visitor_id++;
        if (candidate == 0U) candidate = s_next_visitor_id++;
        bool in_use = false;
        for (size_t index = 0U; index < WEB_SERVER_CLIENT_LIMIT; ++index) {
            if (s_clients[index].visitor_id == candidate) {
                in_use = true;
                break;
            }
        }
        if (!in_use) return candidate;
    }
    return 0U;
}

static uint32_t track_http_client_ex(httpd_req_t *request,
                                     bool visitor_nudge_poll,
                                     bool *poll_rate_limited)
{
    if (poll_rate_limited != NULL) *poll_rate_limited = false;
    if (request == NULL) return 0U;

    const int socket_fd = httpd_req_to_sockfd(request);
    if (socket_fd < 0) {
        ESP_LOGW(TAG, "Client monitor could not obtain the HTTP socket");
        return 0U;
    }

    struct sockaddr_storage peer = {0};
    socklen_t peer_length = sizeof(peer);
    if (getpeername(socket_fd, (struct sockaddr *)&peer, &peer_length) != 0) {
        ESP_LOGW(TAG, "Client monitor getpeername(fd=%d) failed, errno=%d",
                 socket_fd, errno);
        return 0U;
    }

    char ip[WEB_SERVER_CLIENT_IP_LEN] = {0};
    const void *address = NULL;
    int address_family = peer.ss_family;
    if (peer.ss_family == AF_INET) {
        const struct sockaddr_in *peer4 = (const struct sockaddr_in *)&peer;
        address = &peer4->sin_addr;
#if LWIP_IPV6
    } else if (peer.ss_family == AF_INET6) {
        const struct sockaddr_in6 *peer6 = (const struct sockaddr_in6 *)&peer;
        if (IN6_IS_ADDR_V4MAPPED(&peer6->sin6_addr)) {
            /* Keep IPv4-mapped dual-stack peers readable as ordinary IPv4. */
            address_family = AF_INET;
            address = &peer6->sin6_addr.s6_addr[12];
        } else {
            address = &peer6->sin6_addr;
        }
#endif
    } else {
        ESP_LOGW(TAG, "Client monitor received unsupported address family %d",
                 (int)peer.ss_family);
        return 0U;
    }

    if (inet_ntop(address_family, address, ip, sizeof(ip)) == NULL || ip[0] == '\0') {
        ESP_LOGW(TAG, "Client monitor could not format the peer IP address (family=%d)",
                 address_family);
        return 0U;
    }

    char agent[192] = {0};
    (void)httpd_req_get_hdr_value_str(request, "User-Agent", agent, sizeof(agent));
    char username[WEB_SERVER_CLIENT_USERNAME_LEN] = {0};
    const char *session_username = web_auth_peek_username(request);
    const bool authenticated = session_username != NULL && session_username[0] != '\0';
    const char *browser = client_browser_name(agent);
    /* Do not create a phantom "Unknown" visitor from a request with no
     * recognizable User-Agent. Authenticated sessions can still be matched
     * by their real session ID without overwriting a known browser label. */
    if (!authenticated && strcmp(browser, "Unknown") == 0) return 0U;
    const bool administrator = authenticated && web_auth_peek_is_admin(request);
    const char *account_role = authenticated
        ? web_auth_peek_role_name(request) : "visitor";
    const uint32_t session_id = authenticated
        ? web_auth_peek_session_id(request) : 0U;
    if (authenticated) {
        (void)strlcpy(username, session_username, sizeof(username));
    }
    const int64_t now_us = esp_timer_get_time();
    const uint32_t now = (uint32_t)(now_us / 1000000LL);
    const uint32_t now_ms = (uint32_t)(now_us / 1000LL);

    bool new_client = false;
    uint32_t visitor_id = 0U;
    portENTER_CRITICAL(&s_clients_lock);
    web_server_client_t *slot = NULL;
    for (size_t i = 0; i < WEB_SERVER_CLIENT_LIMIT; ++i) {
        web_server_client_t *entry = &s_clients[i];
        if (entry->ip_address[0] == '\0') {
            continue;
        }

        const uint32_t age = now - entry->last_seen_seconds;
        const uint32_t retention = entry->authenticated
            ? WEB_CLIENT_AUTH_RETENTION_SECONDS
            : WEB_CLIENT_VISITOR_RETENTION_SECONDS;
        if (age > retention) {
            memset(entry, 0, sizeof(*entry));
            continue;
        }

        /* A successful login turns this IP/browser guest observation into an
         * authenticated session. Remove the grouped visitor row so it does not
         * linger beside the newly authenticated identity. */
        if (authenticated && !entry->authenticated &&
            strcmp(entry->ip_address, ip) == 0 &&
            strcmp(entry->browser, browser) == 0) {
            memset(entry, 0, sizeof(*entry));
            continue;
        }

        if (client_identity_matches(entry, ip, browser, authenticated,
                                    session_id)) {
            if (visitor_nudge_poll && !authenticated) {
                if (entry->nudge_poll_ms != 0U &&
                    (uint32_t)(now_ms - entry->nudge_poll_ms) <
                        WEB_VISITOR_NUDGE_POLL_MIN_INTERVAL_MS) {
                    visitor_id = entry->visitor_id;
                    if (poll_rate_limited != NULL) {
                        *poll_rate_limited = true;
                    }
                    /* A throttled heartbeat must not keep an idle visitor row
                     * alive or inflate its request count. */
                    portEXIT_CRITICAL(&s_clients_lock);
                    return visitor_id;
                }
                entry->nudge_poll_ms = now_ms;
            }
            /* Keep scanning so any stale guest row later in the table is
             * removed as well. Authenticated session IDs are unique. */
            slot = entry;
            continue;
        }

    }

    /* Keep authenticated observations and visitor observations in separate
     * fixed pools. Visitors can never consume an authenticated monitor slot,
     * and a burst of authenticated traffic cannot displace visitor rows. */
    if (slot == NULL) {
        const size_t pool_start = authenticated
            ? 0U : WEB_SERVER_AUTH_CLIENT_LIMIT;
        const size_t pool_end = authenticated
            ? WEB_SERVER_AUTH_CLIENT_LIMIT : WEB_SERVER_CLIENT_LIMIT;
        web_server_client_t *oldest_visitor = NULL;
        uint32_t oldest_visitor_age = 0U;
        for (size_t index = pool_start; index < pool_end; ++index) {
            web_server_client_t *candidate = &s_clients[index];
            if (candidate->ip_address[0] == '\0') {
                slot = candidate;
                break;
            }
            if (!authenticated) {
                const uint32_t age = now - candidate->last_seen_seconds;
                if (oldest_visitor == NULL || age > oldest_visitor_age) {
                    oldest_visitor = candidate;
                    oldest_visitor_age = age;
                }
            }
        }
        /* Visitor overflow replaces only the least-recently-seen visitor.
         * Authenticated observations are never evicted by visitor traffic. */
        if (slot == NULL && !authenticated) {
            slot = oldest_visitor;
        }
    }

    if (slot != NULL) {
        const bool same_client = client_identity_matches(
            slot, ip, browser, authenticated, session_id);
        if (!same_client) {
            memset(slot, 0, sizeof(*slot));
            new_client = true;
        }
        (void)strlcpy(slot->ip_address, ip, sizeof(slot->ip_address));
        if (strcmp(browser, "Unknown") != 0 || !same_client) {
            (void)strlcpy(slot->browser, browser, sizeof(slot->browser));
        }
        (void)strlcpy(slot->role, account_role, sizeof(slot->role));
        if (authenticated) {
            (void)strlcpy(slot->username, username, sizeof(slot->username));
            slot->authenticated = true;
            slot->administrator = administrator;
            slot->session_id = session_id;
            slot->visitor_id = 0U;
            slot->nudge_sequence = 0U;
        } else {
            slot->username[0] = '\0';
            slot->authenticated = false;
            slot->administrator = false;
            slot->session_id = 0U;
            if (!same_client || slot->visitor_id == 0U) {
                slot->visitor_id = allocate_visitor_id_locked();
                slot->nudge_sequence = 0U;
            }
            visitor_id = slot->visitor_id;
            if (visitor_nudge_poll) {
                slot->nudge_poll_ms = now_ms;
            }
        }
        if (slot->request_count < UINT32_MAX) slot->request_count++;
        slot->last_seen_seconds = now;
        slot->active = true;
    }
    portEXIT_CRITICAL(&s_clients_lock);

    if (new_client) {
        ESP_LOGI(TAG, "Client monitor observed %s (%s), account=%s",
                 ip, browser, authenticated ? username : "visitor");
    }
    return visitor_id;
}

static uint32_t track_http_client(httpd_req_t *request)
{
    sys_mon_sample_current_task_stack(SYS_MON_TASK_HTTPD,
                                     SIBOS_CFG_WEB_SERVER_HTTPD_STACK_SIZE);
    return track_http_client_ex(request, false, NULL);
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
        const uint32_t retention = entry->authenticated
            ? WEB_CLIENT_AUTH_RETENTION_SECONDS
            : WEB_CLIENT_VISITOR_RETENTION_SECONDS;
        if (age > retention) {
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

static uint32_t get_visitor_nudge_sequence(uint32_t visitor_id)
{
    if (visitor_id == 0U) return 0U;
    uint32_t sequence = 0U;
    portENTER_CRITICAL(&s_clients_lock);
    for (size_t index = 0U; index < WEB_SERVER_CLIENT_LIMIT; ++index) {
        const web_server_client_t *client = &s_clients[index];
        if (client->visitor_id == visitor_id && !client->authenticated) {
            sequence = client->nudge_sequence;
            break;
        }
    }
    portEXIT_CRITICAL(&s_clients_lock);
    return sequence;
}

esp_err_t web_server_nudge_visitor(uint32_t visitor_id)
{
    if (visitor_id == 0U) return ESP_ERR_INVALID_ARG;
    if (s_http_server == NULL) return ESP_ERR_INVALID_STATE;

    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000000LL);
    esp_err_t result = ESP_ERR_NOT_FOUND;
    portENTER_CRITICAL(&s_clients_lock);
    for (size_t index = 0U; index < WEB_SERVER_CLIENT_LIMIT; ++index) {
        web_server_client_t *client = &s_clients[index];
        if (client->visitor_id != visitor_id || client->authenticated) continue;
        if ((now - client->last_seen_seconds) > WEB_CLIENT_ACTIVE_SECONDS) {
            result = ESP_ERR_NOT_FOUND;
            break;
        }
        client->nudge_sequence++;
        if (client->nudge_sequence == 0U) client->nudge_sequence = 1U;
        result = ESP_OK;
        break;
    }
    portEXIT_CRITICAL(&s_clients_lock);
    return result;
}

static esp_err_t revoke_client_session_in_httpd(uint32_t session_id)
{
    const esp_err_t result = web_auth_revoke_session(session_id);
    if (result != ESP_OK) return result;

    portENTER_CRITICAL(&s_clients_lock);
    for (size_t index = 0U; index < WEB_SERVER_CLIENT_LIMIT; ++index) {
        if (s_clients[index].session_id == session_id) {
            memset(&s_clients[index], 0, sizeof(s_clients[index]));
        }
    }
    portEXIT_CRITICAL(&s_clients_lock);
    return ESP_OK;
}

static void prune_revoked_client_sessions(void)
{
    uint32_t session_ids[WEB_SERVER_CLIENT_LIMIT] = {0};
    bool session_active[WEB_SERVER_CLIENT_LIMIT] = {false};

    portENTER_CRITICAL(&s_clients_lock);
    for (size_t index = 0U; index < WEB_SERVER_CLIENT_LIMIT; ++index) {
        if (s_clients[index].authenticated) {
            session_ids[index] = s_clients[index].session_id;
        }
    }
    portEXIT_CRITICAL(&s_clients_lock);

    for (size_t index = 0U; index < WEB_SERVER_CLIENT_LIMIT; ++index) {
        if (session_ids[index] != 0U) {
            session_active[index] = web_auth_session_is_active(session_ids[index]);
        }
    }

    portENTER_CRITICAL(&s_clients_lock);
    for (size_t index = 0U; index < WEB_SERVER_CLIENT_LIMIT; ++index) {
        web_server_client_t *client = &s_clients[index];
        if (!client->authenticated) continue;
        bool still_active = false;
        for (size_t candidate = 0U; candidate < WEB_SERVER_CLIENT_LIMIT; ++candidate) {
            if (session_ids[candidate] != 0U &&
                session_ids[candidate] == client->session_id &&
                session_active[candidate]) {
                still_active = true;
                break;
            }
        }
        if (!still_active) memset(client, 0, sizeof(*client));
    }
    portEXIT_CRITICAL(&s_clients_lock);
}

static void web_server_admin_action_work(void *argument)
{
    web_server_admin_action_request_t *request =
        (web_server_admin_action_request_t *)argument;
    if (request == NULL) return;

    esp_err_t result = ESP_ERR_INVALID_ARG;
    if (request->type == WEB_SERVER_ADMIN_ACTION_REVOKE_SESSION) {
        result = revoke_client_session_in_httpd(request->session_id);
    } else if (request->type == WEB_SERVER_ADMIN_ACTION_DELETE_USER) {
        result = web_auth_delete_user(request->username);
    }

    if (result == ESP_OK) {
        portENTER_CRITICAL(&s_clients_lock);
        for (size_t index = 0U; index < WEB_SERVER_CLIENT_LIMIT; ++index) {
            web_server_client_t *client = &s_clients[index];
            if (request->type == WEB_SERVER_ADMIN_ACTION_DELETE_USER &&
                       client->authenticated && !client->administrator &&
                       strcmp(client->username, request->username) == 0) {
                memset(client, 0, sizeof(*client));
            }
        }
        portEXIT_CRITICAL(&s_clients_lock);
    }

    portENTER_CRITICAL(&s_admin_action_lock);
    s_admin_action_result.request_id = request->request_id;
    s_admin_action_result.result = result;
    s_admin_action_result_ready = true;
    s_admin_action_pending = false;
    portEXIT_CRITICAL(&s_admin_action_lock);

    memset(request, 0, sizeof(*request));
    heap_caps_free(request);
}

esp_err_t web_server_queue_admin_action(
    const web_server_admin_action_request_t *request)
{
    if (request == NULL || request->request_id == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    if ((request->type == WEB_SERVER_ADMIN_ACTION_REVOKE_SESSION &&
         request->session_id == 0U) ||
        (request->type == WEB_SERVER_ADMIN_ACTION_DELETE_USER &&
         (request->username[0] == '\0' ||
          memchr(request->username, '\0', sizeof(request->username)) == NULL)) ||
        (request->type != WEB_SERVER_ADMIN_ACTION_REVOKE_SESSION &&
         request->type != WEB_SERVER_ADMIN_ACTION_DELETE_USER)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_http_server == NULL) return ESP_ERR_INVALID_STATE;

    web_server_admin_action_request_t *work =
        web_server_alloc_buffer(sizeof(*work));
    if (work == NULL) return ESP_ERR_NO_MEM;
    *work = *request;

    portENTER_CRITICAL(&s_admin_action_lock);
    const bool busy = s_admin_action_pending || s_admin_action_result_ready;
    if (!busy) s_admin_action_pending = true;
    portEXIT_CRITICAL(&s_admin_action_lock);
    if (busy) {
        heap_caps_free(work);
        return ESP_ERR_INVALID_STATE;
    }

    const esp_err_t queue_error =
        httpd_queue_work(s_http_server, web_server_admin_action_work, work);
    if (queue_error != ESP_OK) {
        portENTER_CRITICAL(&s_admin_action_lock);
        s_admin_action_pending = false;
        portEXIT_CRITICAL(&s_admin_action_lock);
        memset(work, 0, sizeof(*work));
        heap_caps_free(work);
        return queue_error;
    }
    return ESP_OK;
}

bool web_server_take_admin_action_result(
    web_server_admin_action_result_t *result)
{
    if (result == NULL) return false;

    bool available = false;
    portENTER_CRITICAL(&s_admin_action_lock);
    if (s_admin_action_result_ready) {
        *result = s_admin_action_result;
        memset(&s_admin_action_result, 0, sizeof(s_admin_action_result));
        s_admin_action_result_ready = false;
        available = true;
    }
    portEXIT_CRITICAL(&s_admin_action_lock);
    return available;
}

/* Static browser assets embedded from the project-level website/ directory. */
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");
extern const uint8_t style_css_start[] asm("_binary_style_css_start");
extern const uint8_t style_css_end[] asm("_binary_style_css_end");
extern const uint8_t app_js_start[] asm("_binary_app_js_start");
extern const uint8_t app_js_end[] asm("_binary_app_js_end");
extern const uint8_t favicon_png_start[] asm("_binary_favicon_png_start");
extern const uint8_t favicon_png_end[] asm("_binary_favicon_png_end");
extern const uint8_t fa_solid_900_woff2_start[]
    asm("_binary_fa_solid_900_woff2_start");
extern const uint8_t fa_solid_900_woff2_end[]
    asm("_binary_fa_solid_900_woff2_end");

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

    control_manager_status_t control_status = {0};
    if (control_manager_get_status(&control_status) == ESP_OK) {
        status->output_on = control_status.output_on;
        status->switch_on = control_status.switch_on;
        status->switch_valid = control_status.switch_valid;
        status->switch_boot_lockout = control_status.switch_boot_lockout;
        (void)strlcpy(status->output_source,
                      control_manager_source_name(control_status.output_source),
                      sizeof(status->output_source));
    }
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
    return web_server_set_output_with_result(enabled, NULL);
}

esp_err_t web_server_set_output_with_result(bool enabled, bool *state_changed)
{
    if (state_changed != NULL) {
        *state_changed = false;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    return control_manager_set_output_with_result(
        enabled, CONTROL_OUTPUT_SOURCE_WEB, state_changed);
}

static esp_err_t send_embedded_asset(httpd_req_t *request,
                                      const uint8_t *start,
                                      const uint8_t *end,
                                      const char *content_type,
                                      const char *cache_control,
                                      bool strip_trailing_nul)
{
    if (start == NULL || end == NULL || end < start) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Static asset is unavailable.");
    }

    /*
     * ESP-IDF EMBED_TXTFILES appends a NUL terminator before the *_end
     * symbol. Strip it from text assets only. Binary assets such as WOFF2
     * fonts may legitimately end in 0x00 and must be sent byte-for-byte.
     */
    size_t asset_length = (size_t)(end - start);
    if (strip_trailing_nul && asset_length > 0U &&
        start[asset_length - 1U] == '\0') {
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
                               "text/html; charset=utf-8", "no-cache", true);
}

static esp_err_t stylesheet_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    return send_embedded_asset(request, style_css_start, style_css_end,
                               "text/css; charset=utf-8", "no-cache", true);
}

static esp_err_t javascript_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    return send_embedded_asset(request, app_js_start, app_js_end,
                               "application/javascript; charset=utf-8",
                               "no-cache", true);
}

static esp_err_t favicon_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    return send_embedded_asset(request,
                               favicon_png_start, favicon_png_end,
                               "image/png", "public, max-age=86400", false);
}

static esp_err_t fontawesome_solid_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    return send_embedded_asset(request,
                               fa_solid_900_woff2_start,
                               fa_solid_900_woff2_end,
                               "font/woff2",
                               "public, max-age=31536000, immutable", false);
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

static esp_err_t status_send_response(httpd_req_t *request,
                                      bool output_changed)
{
    if (web_auth_require_session(request) != ESP_OK) {
        return ESP_OK;
    }

    web_server_status_t server_status = {0};
    wifi_manager_status_t wifi_status = {0};
    (void)web_server_get_status(&server_status);
    (void)wifi_manager_get_status(&wifi_status);

    char escaped_ssid[(WIFI_MANAGER_SSID_MAX_LEN * 6U) + 1U] = {0};
    char response[512] = {0};
    json_escape_string(wifi_status.ssid, escaped_ssid, sizeof(escaped_ssid));

    (void)snprintf(response, sizeof(response),
                   "{\"output\":%s,\"output_changed\":%s,\"gpio\":%d,\"server\":\"%s\","
                   "\"port\":%u,\"output_source\":\"%s\","
                   "\"switch\":{\"valid\":%s,\"on\":%s,\"boot_lockout\":%s},"
                   "\"wifi\":{\"state\":\"%s\","
                   "\"ssid\":\"%s\",\"ip\":\"%s\"}}",
                   server_status.output_on ? "true" : "false",
                   output_changed ? "true" : "false",
                   server_status.gpio_num,
                   server_state_name(server_status.state),
                   (unsigned)server_status.port,
                   server_status.output_source,
                   server_status.switch_valid ? "true" : "false",
                   server_status.switch_on ? "true" : "false",
                   server_status.switch_boot_lockout ? "true" : "false",
                   wifi_state_name(wifi_status.state),
                   escaped_ssid,
                   wifi_status.ip_address);

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    return httpd_resp_sendstr(request, response);
}

static esp_err_t status_get_handler(httpd_req_t *request)
{
    return status_send_response(request, false);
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

    char rtc_temperature[20], mcu_temperature[20], ds18b20_temperature[20];
    char ina_bus_voltage[20], ina_shunt_voltage[20], ina_current[20], ina_power[20];
    char pzem004_voltage[20], pzem004_current[20], pzem004_power[20];
    char pzem004_frequency[20], pzem004_factor[20], pzem004_energy[20];
    char pzem017_voltage[20], pzem017_current[20], pzem017_power[20], pzem017_energy[20];

    json_format_float(rtc_temperature, sizeof(rtc_temperature),
                      snapshot.rtc_temperature_c, snapshot.rtc_temperature_valid);
    json_format_float(mcu_temperature, sizeof(mcu_temperature),
                      snapshot.mcu_temperature_c, snapshot.mcu_temperature_valid);
    json_format_float(ds18b20_temperature, sizeof(ds18b20_temperature),
                      snapshot.ds18b20_temperature_c,
                      snapshot.ds18b20_temperature_valid);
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
    const char *ds18b20_error =
        esp_err_to_name(snapshot.ds18b20_temperature_last_error);
    const char *ina_error = esp_err_to_name(snapshot.ina226_last_error);
    const char *pzem004_error = esp_err_to_name(snapshot.pzem004t_last_error);
    const char *pzem017_error = esp_err_to_name(snapshot.pzem017_last_error);

    const size_t response_size = 4096U;
    char *response = web_server_alloc_buffer(response_size);
    if (response == NULL) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Not enough memory for sensor telemetry.");
    }
    const int length = snprintf(
        response, response_size,
        "{\"available\":true,\"sequence\":%lu,\"sampled_at_us\":%lld,\"sample_age_ms\":%llu,"
        "\"rtc\":{\"status\":\"%s\",\"valid\":%s,\"time_valid\":%s,\"datetime\":%s,"
        "\"temperature_valid\":%s,\"temperature_c\":%s,\"last_error\":\"%s\",\"last_error_code\":%d,"
        "\"init_attempts\":%lu,\"consecutive_failures\":%lu},"
        "\"mcu_temperature\":{\"status\":\"%s\",\"valid\":%s,\"temperature_c\":%s,\"last_error\":\"%s\",\"last_error_code\":%d},"
        "\"ds18b20\":{\"status\":\"%s\",\"valid\":%s,\"temperature_c\":%s,\"last_error\":\"%s\",\"last_error_code\":%d},"
        "\"ina226\":{\"status\":\"%s\",\"valid\":%s,\"bus_voltage_v\":%s,\"shunt_voltage_v\":%s,"
        "\"current_a\":%s,\"power_w\":%s,\"last_error\":\"%s\",\"last_error_code\":%d,"
        "\"init_attempts\":%lu,\"consecutive_failures\":%lu},"
        "\"pzem004t\":{\"status\":\"%s\",\"valid\":%s,\"voltage_v\":%s,\"current_a\":%s,"
        "\"active_power_w\":%s,\"energy_wh\":%s,\"frequency_hz\":%s,\"power_factor\":%s,"
        "\"alarm\":%s,\"last_error\":\"%s\",\"last_error_code\":%d,"
        "\"init_attempts\":%lu,\"consecutive_failures\":%lu},"
        "\"pzem017\":{\"status\":\"%s\",\"valid\":%s,\"voltage_v\":%s,\"current_a\":%s,"
        "\"power_w\":%s,\"energy_wh\":%s,\"high_voltage_alarm\":%s,\"low_voltage_alarm\":%s,"
        "\"last_error\":\"%s\",\"last_error_code\":%d,\"init_attempts\":%lu,\"consecutive_failures\":%lu},"
        "\"main_battery\":{\"chemistry\":\"%s\",\"capacity_ah\":%.2f,\"capacity_mah\":%lu,\"soc_valid\":false,\"soc_percent\":null},"
        "\"mcu_battery\":{\"soc_valid\":false,\"soc_percent\":null},"
        "\"system\":{\"uptime_seconds\":%lu,"
        "\"memory\":{"
        "\"internal_sram\":{\"valid\":%s,\"total_bytes\":%llu,\"free_bytes\":%llu,\"minimum_free_bytes\":%llu,\"largest_free_block_bytes\":%llu},"
        "\"psram\":{\"valid\":%s,\"total_bytes\":%llu,\"free_bytes\":%llu,\"minimum_free_bytes\":%llu,\"largest_free_block_bytes\":%llu},"
        "\"internal_dma\":{\"valid\":%s,\"total_bytes\":%llu,\"free_bytes\":%llu,\"minimum_free_bytes\":%llu,\"largest_free_block_bytes\":%llu},"
        "\"task_stacks\":{"
        "\"core0_stack\":{\"valid\":%s,\"total_bytes\":%lu,\"minimum_free_bytes\":%lu,\"peak_used_bytes\":%lu},"
        "\"core1_stack\":{\"valid\":%s,\"total_bytes\":%lu,\"minimum_free_bytes\":%lu,\"peak_used_bytes\":%lu},"
        "\"httpd_stack\":{\"valid\":%s,\"total_bytes\":%lu,\"minimum_free_bytes\":%lu,\"peak_used_bytes\":%lu},"
        "\"terminal_usb_stack\":{\"valid\":%s,\"total_bytes\":%lu,\"minimum_free_bytes\":%lu,\"peak_used_bytes\":%lu},"
        "\"terminal_web_stack\":{\"valid\":%s,\"total_bytes\":%lu,\"minimum_free_bytes\":%lu,\"peak_used_bytes\":%lu},"
        "\"control_switch_stack\":{\"valid\":%s,\"total_bytes\":%lu,\"minimum_free_bytes\":%lu,\"peak_used_bytes\":%lu},"
        "\"control_buzzer_stack\":{\"valid\":%s,\"total_bytes\":%lu,\"minimum_free_bytes\":%lu,\"peak_used_bytes\":%lu}}},"
        "\"storage\":{"
        "\"nvs\":{\"valid\":%s,\"partition_size_bytes\":%llu,\"used_entries\":%lu,\"free_entries\":%lu,\"available_entries\":%lu,\"total_entries\":%lu,\"namespace_count\":%lu},"
        "\"sd\":{\"enabled\":%s,\"mounted\":%s,\"valid\":%s,\"total_bytes\":%llu,\"free_bytes\":%llu},"
        "\"littlefs\":{\"partition_present\":%s,\"mounted\":%s,\"valid\":%s,"
        "\"partition_size_bytes\":%llu,\"total_bytes\":%llu,\"used_bytes\":%llu,\"free_bytes\":%llu}}}}",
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
        snapshot.ds18b20_temperature_valid ? "ready" :
            (snapshot.ds18b20_temperature_last_error == ESP_ERR_NOT_SUPPORTED ? "disabled" : "unavailable"),
        snapshot.ds18b20_temperature_valid ? "true" : "false",
        ds18b20_temperature, ds18b20_error,
        (int)snapshot.ds18b20_temperature_last_error,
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
        (unsigned long)snapshot.pzem017_consecutive_failures,
        BATTERY_MAIN_PACK_CHEMISTRY,
        (double)BATTERY_MAIN_PACK_CAPACITY_AH,
        (unsigned long)BATTERY_MAIN_PACK_CAPACITY_MAH,
        (unsigned long)snapshot.system.uptime_seconds,
        snapshot.system.internal_sram.valid ? "true" : "false",
        (unsigned long long)snapshot.system.internal_sram.total_bytes,
        (unsigned long long)snapshot.system.internal_sram.free_bytes,
        (unsigned long long)snapshot.system.internal_sram.minimum_free_bytes,
        (unsigned long long)snapshot.system.internal_sram.largest_free_block_bytes,
        snapshot.system.psram.valid ? "true" : "false",
        (unsigned long long)snapshot.system.psram.total_bytes,
        (unsigned long long)snapshot.system.psram.free_bytes,
        (unsigned long long)snapshot.system.psram.minimum_free_bytes,
        (unsigned long long)snapshot.system.psram.largest_free_block_bytes,
        snapshot.system.internal_dma.valid ? "true" : "false",
        (unsigned long long)snapshot.system.internal_dma.total_bytes,
        (unsigned long long)snapshot.system.internal_dma.free_bytes,
        (unsigned long long)snapshot.system.internal_dma.minimum_free_bytes,
        (unsigned long long)snapshot.system.internal_dma.largest_free_block_bytes,
        snapshot.system.task_stacks.core0_stack.valid ? "true" : "false",
        (unsigned long)snapshot.system.task_stacks.core0_stack.total_bytes,
        (unsigned long)snapshot.system.task_stacks.core0_stack.minimum_free_bytes,
        (unsigned long)snapshot.system.task_stacks.core0_stack.peak_used_bytes,
        snapshot.system.task_stacks.core1_stack.valid ? "true" : "false",
        (unsigned long)snapshot.system.task_stacks.core1_stack.total_bytes,
        (unsigned long)snapshot.system.task_stacks.core1_stack.minimum_free_bytes,
        (unsigned long)snapshot.system.task_stacks.core1_stack.peak_used_bytes,
        snapshot.system.task_stacks.httpd_stack.valid ? "true" : "false",
        (unsigned long)snapshot.system.task_stacks.httpd_stack.total_bytes,
        (unsigned long)snapshot.system.task_stacks.httpd_stack.minimum_free_bytes,
        (unsigned long)snapshot.system.task_stacks.httpd_stack.peak_used_bytes,
        snapshot.system.task_stacks.terminal_usb_stack.valid ? "true" : "false",
        (unsigned long)snapshot.system.task_stacks.terminal_usb_stack.total_bytes,
        (unsigned long)snapshot.system.task_stacks.terminal_usb_stack.minimum_free_bytes,
        (unsigned long)snapshot.system.task_stacks.terminal_usb_stack.peak_used_bytes,
        snapshot.system.task_stacks.terminal_web_stack.valid ? "true" : "false",
        (unsigned long)snapshot.system.task_stacks.terminal_web_stack.total_bytes,
        (unsigned long)snapshot.system.task_stacks.terminal_web_stack.minimum_free_bytes,
        (unsigned long)snapshot.system.task_stacks.terminal_web_stack.peak_used_bytes,
        snapshot.system.task_stacks.control_switch_stack.valid ? "true" : "false",
        (unsigned long)snapshot.system.task_stacks.control_switch_stack.total_bytes,
        (unsigned long)snapshot.system.task_stacks.control_switch_stack.minimum_free_bytes,
        (unsigned long)snapshot.system.task_stacks.control_switch_stack.peak_used_bytes,
        snapshot.system.task_stacks.control_buzzer_stack.valid ? "true" : "false",
        (unsigned long)snapshot.system.task_stacks.control_buzzer_stack.total_bytes,
        (unsigned long)snapshot.system.task_stacks.control_buzzer_stack.minimum_free_bytes,
        (unsigned long)snapshot.system.task_stacks.control_buzzer_stack.peak_used_bytes,
        snapshot.system.nvs.valid ? "true" : "false",
        (unsigned long long)snapshot.system.nvs.partition_size_bytes,
        (unsigned long)snapshot.system.nvs.used_entries,
        (unsigned long)snapshot.system.nvs.free_entries,
        (unsigned long)snapshot.system.nvs.available_entries,
        (unsigned long)snapshot.system.nvs.total_entries,
        (unsigned long)snapshot.system.nvs.namespace_count,
        snapshot.system.sd.enabled ? "true" : "false",
        snapshot.system.sd.mounted ? "true" : "false",
        snapshot.system.sd.valid ? "true" : "false",
        (unsigned long long)snapshot.system.sd.total_bytes,
        (unsigned long long)snapshot.system.sd.free_bytes,
        snapshot.system.littlefs.partition_present ? "true" : "false",
        snapshot.system.littlefs.mounted ? "true" : "false",
        snapshot.system.littlefs.valid ? "true" : "false",
        (unsigned long long)snapshot.system.littlefs.partition_size_bytes,
        (unsigned long long)snapshot.system.littlefs.total_bytes,
        (unsigned long long)snapshot.system.littlefs.used_bytes,
        (unsigned long long)snapshot.system.littlefs.free_bytes);

    if (length < 0 || (size_t)length >= response_size) {
        ESP_LOGE(TAG, "Sensor telemetry JSON exceeded response buffer");
        heap_caps_free(response);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Sensor telemetry response is too large.");
    }

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    const esp_err_t send_error = httpd_resp_send(request, response, length);
    heap_caps_free(response);
    return send_error;
}



static bool telemetry_history_json_append(char *buffer, size_t capacity,
                                          size_t *used, const char *format, ...)
{
    if (buffer == NULL || used == NULL || format == NULL || *used >= capacity)
        return false;
    va_list args;
    va_start(args, format);
    const int length = vsnprintf(buffer + *used, capacity - *used, format, args);
    va_end(args);
    if (length < 0 || (size_t)length >= capacity - *used) return false;
    *used += (size_t)length;
    return true;
}

static esp_err_t telemetry_history_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_session(request) != ESP_OK) return ESP_OK;

    char date[TELEMETRY_HISTORY_DATE_LENGTH] = {0};
    char missing[24] = {0};
    char query[128] = {0};
    const size_t query_length = httpd_req_get_url_query_len(request);
    if (query_length >= sizeof(query)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "History query is too long.");
    }
    if (query_length > 0U &&
        httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "Invalid history query.");
    }

    if (query_length > 0U) {
        (void)httpd_query_key_value(query, "date", date, sizeof(date));
        (void)httpd_query_key_value(query, "missing", missing, sizeof(missing));
    }

    if (date[0] == '\0' &&
        telemetry_history_get_today_date(date) != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Local date is not available.");
    }

    telemetry_history_missing_policy_t policy =
        TELEMETRY_HISTORY_MISSING_UNAVAILABLE;
    if (missing[0] != '\0') {
        if (strcmp(missing, "zero") == 0) {
            policy = TELEMETRY_HISTORY_MISSING_ZERO;
        } else if (strcmp(missing, "unavailable") != 0) {
            return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                       "missing must be unavailable or zero.");
        }
    }

    telemetry_history_snapshot_t *history =
        web_server_alloc_buffer(sizeof(*history));
    if (history == NULL) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Not enough memory for telemetry history.");
    }

    esp_err_t error = ESP_ERR_NOT_FOUND;
    if (telemetry_history_copy_today(history) == ESP_OK &&
        strcmp(history->date, date) == 0) {
        error = history->file_available ? ESP_OK : ESP_ERR_NOT_FOUND;
        if (policy == TELEMETRY_HISTORY_MISSING_ZERO) {
            for (size_t i = 0U; i < history->count; ++i) {
                telemetry_history_point_t *point = &history->points[i];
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
        }
    } else {
        error = telemetry_history_read_day(date, policy, history);
    }

    if (error == ESP_ERR_INVALID_ARG) {
        heap_caps_free(history);
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "The requested history date is invalid.");
    }
    if (error != ESP_OK && error != ESP_ERR_NOT_FOUND) {
        heap_caps_free(history);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Telemetry history is temporarily unavailable.");
    }

    const size_t response_size = 32768U;
    char *response = web_server_alloc_buffer(response_size);
    if (response == NULL) {
        heap_caps_free(history);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Not enough memory to format telemetry history.");
    }

    size_t used = 0U;
    bool ok = telemetry_history_json_append(
        response, response_size, &used,
        "{\"available\":%s,\"reason\":\"%s\",\"date\":\"%s\","
        "\"missing_policy\":\"%s\",\"truncated\":%s,\"count\":%u,\"samples\":[",
        history->file_available ? "true" : "false",
        history->file_available ? "ok" : "no_file",
        history->date,
        policy == TELEMETRY_HISTORY_MISSING_ZERO ? "zero" : "unavailable",
        history->truncated ? "true" : "false",
        (unsigned)history->count);

    for (size_t i = 0U; ok && i < history->count; ++i) {
        const telemetry_history_point_t *point = &history->points[i];
        char p017[24] = "null";
        char p004[24] = "null";
        char ina[24] = "null";
        if (point->pzem017_voltage_valid || point->pzem017_voltage_zero_filled)
            (void)snprintf(p017, sizeof(p017), "%.6g",
                           (double)point->pzem017_voltage_v);
        if (point->pzem004t_power_valid || point->pzem004t_power_zero_filled)
            (void)snprintf(p004, sizeof(p004), "%.6g",
                           (double)point->pzem004t_active_power_w);
        if (point->ina226_power_valid || point->ina226_power_zero_filled)
            (void)snprintf(ina, sizeof(ina), "%.6g",
                           (double)point->ina226_power_w);

        ok = telemetry_history_json_append(
            response, response_size, &used,
            "%s{\"epoch_ms\":%llu,\"sequence\":%lu,"
            "\"pzem017_voltage_v\":%s,\"pzem017_voltage_valid\":%s,"
            "\"pzem017_voltage_zero_filled\":%s,"
            "\"pzem004t_active_power_w\":%s,\"pzem004t_power_valid\":%s,"
            "\"pzem004t_power_zero_filled\":%s,"
            "\"ina226_power_w\":%s,\"ina226_power_valid\":%s,"
            "\"ina226_power_zero_filled\":%s}",
            i == 0U ? "" : ",",
            (unsigned long long)point->epoch_ms,
            (unsigned long)point->sequence,
            p017, point->pzem017_voltage_valid ? "true" : "false",
            point->pzem017_voltage_zero_filled ? "true" : "false",
            p004, point->pzem004t_power_valid ? "true" : "false",
            point->pzem004t_power_zero_filled ? "true" : "false",
            ina, point->ina226_power_valid ? "true" : "false",
            point->ina226_power_zero_filled ? "true" : "false");
    }
    if (ok) {
        ok = telemetry_history_json_append(response, response_size, &used, "]}");
    }
    heap_caps_free(history);

    if (!ok) {
        heap_caps_free(response);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Telemetry history response is too large.");
    }

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    const esp_err_t send_error = httpd_resp_send(request, response, used);
    heap_caps_free(response);
    return send_error;
}

#define WEB_SERVER_FILE_LIST_LIMIT 64U
#define WEB_SERVER_SD_PREVIEW_MAX_BYTES  (64ULL * 1024ULL)
#define WEB_SERVER_SD_PREVIEW_BYTES       1024U
#define WEB_SERVER_SD_HEX_PREVIEW_BYTES    256U
#define WEB_SERVER_SD_HEX_LINE_BYTES        16U
#define WEB_SERVER_SD_TRANSFER_MAX_BYTES (8ULL * 1024ULL * 1024ULL)
#define WEB_SERVER_SD_TRANSFER_CHUNK     1024U

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
static int sd_url_hex_value(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

/* ESP-IDF's query helpers copy raw URL bytes; decode the path before using it
 * with FATFS. Reject malformed escapes and encoded NUL to avoid truncation. */
static esp_err_t sd_decode_url_component(const char *encoded,
                                         char *decoded,
                                         size_t decoded_size)
{
    if (encoded == NULL || decoded == NULL || decoded_size == 0U) {
        return ESP_ERR_INVALID_ARG;
    }

    size_t used = 0U;
    for (const char *cursor = encoded; *cursor != '\0'; ++cursor) {
        unsigned char value = (unsigned char)*cursor;
        if (value == '%') {
            if (cursor[1] == '\0' || cursor[2] == '\0') {
                decoded[0] = '\0';
                return ESP_ERR_INVALID_ARG;
            }
            const int high = sd_url_hex_value(cursor[1]);
            const int low = sd_url_hex_value(cursor[2]);
            if (high < 0 || low < 0) {
                decoded[0] = '\0';
                return ESP_ERR_INVALID_ARG;
            }
            value = (unsigned char)((high << 4) | low);
            cursor += 2;
        } else if (value == '+') {
            value = ' ';
        }

        if (value == '\0') {
            decoded[0] = '\0';
            return ESP_ERR_INVALID_ARG;
        }
        if (used + 1U >= decoded_size) {
            decoded[0] = '\0';
            return ESP_ERR_INVALID_SIZE;
        }
        decoded[used++] = (char)value;
    }
    decoded[used] = '\0';
    return ESP_OK;
}

static esp_err_t sd_get_relative_path_from_query(httpd_req_t *request,
                                                  char *relative_path,
                                                  size_t path_size)
{
    if (request == NULL || relative_path == NULL || path_size == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    relative_path[0] = '\0';

    /* A maximum 127-byte decoded path can occupy 381 escaped bytes plus the
     * "path=" key, so keep enough room for a fully escaped valid path. */
    char query[448] = {0};
    char encoded_path[384] = {0};
    const size_t query_length = httpd_req_get_url_query_len(request);
    if (query_length == 0U || query_length >= sizeof(query)) {
        return query_length == 0U ? ESP_OK : ESP_ERR_INVALID_SIZE;
    }

    esp_err_t error = httpd_req_get_url_query_str(request, query,
                                                   sizeof(query));
    if (error != ESP_OK) return error;
    error = httpd_query_key_value(query, "path", encoded_path,
                                  sizeof(encoded_path));
    if (error != ESP_OK) return error;
    return sd_decode_url_component(encoded_path, relative_path, path_size);
}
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
        /* NUL terminates the final component; it is not an invalid path byte. */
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

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
/* Small operation wrappers keep each FATFS call serialized with telemetry. */
static int sd_web_stat(const char *path, struct stat *info)
{
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return -1; }
    const int result = stat(path, info); const int saved_errno = errno;
    storage_manager_sd_io_unlock(); errno = saved_errno; return result;
}
static int sd_web_mkdir(const char *path, mode_t mode)
{
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return -1; }
    const int result = mkdir(path, mode); const int saved_errno = errno;
    storage_manager_sd_io_unlock();
    if (result == 0) storage_manager_sd_stats_invalidate();
    errno = saved_errno; return result;
}
static int sd_web_rmdir(const char *path)
{
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return -1; }
    const int result = rmdir(path); const int saved_errno = errno;
    storage_manager_sd_io_unlock();
    if (result == 0) storage_manager_sd_stats_invalidate();
    errno = saved_errno; return result;
}
static int sd_web_unlink(const char *path)
{
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return -1; }
    const int result = unlink(path); const int saved_errno = errno;
    storage_manager_sd_io_unlock();
    if (result == 0) storage_manager_sd_stats_invalidate();
    errno = saved_errno; return result;
}
static int sd_web_remove(const char *path)
{
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return -1; }
    const int result = remove(path); const int saved_errno = errno;
    storage_manager_sd_io_unlock();
    if (result == 0) storage_manager_sd_stats_invalidate();
    errno = saved_errno; return result;
}
static int sd_web_rename(const char *source, const char *destination)
{
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return -1; }
    const int result = rename(source, destination); const int saved_errno = errno;
    storage_manager_sd_io_unlock();
    if (result == 0) storage_manager_sd_stats_invalidate();
    errno = saved_errno; return result;
}
static FILE *sd_web_fopen(const char *path, const char *mode)
{
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return NULL; }
    FILE *file = fopen(path, mode); const int saved_errno = errno;
    storage_manager_sd_io_unlock(); errno = saved_errno; return file;
}
static size_t sd_web_fread(FILE *file, void *buffer, size_t length, bool *read_failed)
{
    if (read_failed != NULL) *read_failed = true;
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return 0U; }
    const size_t result = fread(buffer, 1U, length, file);
    if (read_failed != NULL) *read_failed = ferror(file) != 0;
    storage_manager_sd_io_unlock(); return result;
}
static size_t sd_web_fwrite(const void *buffer, size_t length, FILE *file)
{
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return 0U; }
    const size_t result = fwrite(buffer, 1U, length, file);
    storage_manager_sd_io_unlock(); return result;
}
static int sd_web_fflush(FILE *file)
{
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return -1; }
    const int result = fflush(file); const int saved_errno = errno;
    storage_manager_sd_io_unlock(); errno = saved_errno; return result;
}
static int sd_web_fclose(FILE *file)
{
    if (storage_manager_sd_io_lock(pdMS_TO_TICKS(10000)) != ESP_OK) { errno = EBUSY; return -1; }
    const int result = fclose(file); const int saved_errno = errno;
    storage_manager_sd_io_unlock(); errno = saved_errno; return result;
}
#endif

static esp_err_t files_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_session(request) != ESP_OK) {
        return ESP_OK;
    }

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (!sd_card_is_mounted()) {
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_sendstr(request,
                                  "{\"available\":false,\"reason\":\"not_mounted\"}");
    }

    char relative_path[128] = {0};
    if (sd_get_relative_path_from_query(request, relative_path,
                                        sizeof(relative_path)) != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "Invalid file-list path.");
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

    typedef struct {
        char name[STORAGE_MANAGER_ENTRY_NAME_MAX];
        uint64_t size_bytes;
        bool is_directory;
    } web_server_file_list_item_t;
    typedef struct {
        char escaped_path[(130U * 6U) + 1U];
        char response_header[900];
        char escaped_name[(STORAGE_MANAGER_ENTRY_NAME_MAX * 6U) + 1U];
        char item_json[1900];
        web_server_file_list_item_t items[WEB_SERVER_FILE_LIST_LIMIT];
    } web_server_file_list_workspace_t;

    web_server_file_list_workspace_t *workspace =
        web_server_alloc_buffer(sizeof(*workspace));
    if (workspace == NULL) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Not enough memory for the directory response.");
    }

    char display_path[130] = {0};
    (void)snprintf(display_path, sizeof(display_path), "/%s", relative_path);
    json_escape_string(display_path, workspace->escaped_path,
                       sizeof(workspace->escaped_path));

    /* Snapshot directory metadata under the shared FATFS mutex, then send HTTP
     * chunks after releasing it so a slow client cannot stall SD telemetry. */
    esp_err_t error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) {
        heap_caps_free(workspace);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "The SD card is busy.");
    }
    errno = 0;
    DIR *directory = opendir(directory_path);
    if (directory == NULL) {
        const int open_errno = errno;
        ESP_LOGE(TAG, "SD web list: opendir failed path='%s' errno=%d (%s)",
                 directory_path, open_errno, strerror(open_errno));
        storage_manager_sd_io_unlock();
        heap_caps_free(workspace);
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
                                   "The requested directory was not found.");
    }

    size_t count = 0U;
    size_t raw_entries = 0U;
    size_t stat_failures = 0U;
    size_t path_failures = 0U;
    int readdir_errno = 0;
    bool truncated = false;
    while (count < WEB_SERVER_FILE_LIST_LIMIT) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (entry == NULL) { readdir_errno = errno; break; }
        raw_entries++;
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0 ||
            strncmp(entry->d_name, ".yotta-upload-", 14U) == 0) {
            continue;
        }

        char full_path[416] = {0};
        const int path_length = snprintf(full_path, sizeof(full_path),
                                         "%s/%s", directory_path, entry->d_name);
        if (path_length < 0 || (size_t)path_length >= sizeof(full_path)) {
            path_failures++;
            continue;
        }
        struct stat info = {0};
        if (stat(full_path, &info) != 0) {
            stat_failures++;
            ESP_LOGW(TAG, "SD web list: stat failed entry='%s' errno=%d (%s)",
                     full_path, errno, strerror(errno));
            continue;
        }

        web_server_file_list_item_t *item = &workspace->items[count];
        (void)strlcpy(item->name, entry->d_name, sizeof(item->name));
        item->is_directory = S_ISDIR(info.st_mode);
        item->size_bytes = item->is_directory ? 0U : (uint64_t)info.st_size;
        count++;
    }

    if (count == WEB_SERVER_FILE_LIST_LIMIT) {
        struct dirent *entry;
        while ((entry = readdir(directory)) != NULL) {
            if (strcmp(entry->d_name, ".") != 0 &&
                strcmp(entry->d_name, "..") != 0 &&
                strncmp(entry->d_name, ".yotta-upload-", 14U) != 0) {
                truncated = true;
                break;
            }
        }
    }
    closedir(directory);
    storage_manager_sd_io_unlock();
    ESP_LOGI(TAG,
             "SD web list: path='%s' raw=%u accepted=%u stat_fail=%u path_fail=%u readdir_errno=%d truncated=%d",
             directory_path, (unsigned)raw_entries, (unsigned)count,
             (unsigned)stat_failures, (unsigned)path_failures,
             readdir_errno, truncated);

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    const int header_length = snprintf(
        workspace->response_header, sizeof(workspace->response_header),
        "{\"available\":true,\"path\":\"%s\",\"items\":[",
        workspace->escaped_path);
    if (header_length < 0 ||
        (size_t)header_length >= sizeof(workspace->response_header)) {
        heap_caps_free(workspace);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not build the directory response.");
    }

    error = httpd_resp_send_chunk(request, workspace->response_header,
                                  header_length);
    for (size_t index = 0U; error == ESP_OK && index < count; ++index) {
        const web_server_file_list_item_t *item = &workspace->items[index];
        json_escape_string(item->name, workspace->escaped_name,
                           sizeof(workspace->escaped_name));
        const int item_length = snprintf(
            workspace->item_json, sizeof(workspace->item_json),
            "%s{\"name\":\"%s\",\"type\":\"%s\",\"size_bytes\":%llu}",
            index == 0U ? "" : ",", workspace->escaped_name,
            item->is_directory ? "directory" : "file",
            (unsigned long long)item->size_bytes);
        if (item_length < 0 ||
            (size_t)item_length >= sizeof(workspace->item_json)) {
            error = ESP_FAIL;
            break;
        }
        error = httpd_resp_send_chunk(request, workspace->item_json, item_length);
    }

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
    if (error == ESP_OK) error = httpd_resp_send_chunk(request, NULL, 0);
    heap_caps_free(workspace);
    return error;
#else
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request,
                              "{\"available\":false,\"reason\":\"disabled\"}");
#endif
}

static esp_err_t send_json_escaped_stream(httpd_req_t *request,
                                               const char *value,
                                               size_t length)
{
    static const char hex[] = "0123456789abcdef";
    char chunk[128];
    size_t used = 0U;

    for (size_t index = 0U; index < length; ++index) {
        const unsigned char ch = (unsigned char)value[index];
        char escaped[6];
        size_t escaped_length = 1U;
        escaped[0] = (char)ch;
        if (ch == '"' || ch == '\\') {
            escaped[0] = '\\';
            escaped[1] = (char)ch;
            escaped_length = 2U;
        } else if (ch < 0x20U) {
            escaped[0] = '\\';
            escaped[1] = 'u';
            escaped[2] = '0';
            escaped[3] = '0';
            escaped[4] = hex[ch >> 4];
            escaped[5] = hex[ch & 0x0fU];
            escaped_length = 6U;
        }

        if (used + escaped_length > sizeof(chunk)) {
            const esp_err_t send_error = httpd_resp_send_chunk(
                request, chunk, (ssize_t)used);
            if (send_error != ESP_OK) return send_error;
            used = 0U;
        }
        memcpy(chunk + used, escaped, escaped_length);
        used += escaped_length;
    }

    if (used > 0U) {
        return httpd_resp_send_chunk(request, chunk, (ssize_t)used);
    }
    return ESP_OK;
}

static bool sd_preview_is_printable_utf8(const uint8_t *bytes, size_t length)
{
    size_t index = 0U;
    while (index < length) {
        const uint8_t first = bytes[index++];
        if (first < 0x80U) {
            if (first == 0U ||
                (first < 0x20U && first != '\n' && first != '\r' && first != '\t') ||
                first == 0x7fU) return false;
            continue;
        }

        uint32_t codepoint = 0U;
        size_t continuation_count = 0U;
        if (first >= 0xc2U && first <= 0xdfU) {
            codepoint = first & 0x1fU;
            continuation_count = 1U;
        } else if (first >= 0xe0U && first <= 0xefU) {
            codepoint = first & 0x0fU;
            continuation_count = 2U;
        } else if (first >= 0xf0U && first <= 0xf4U) {
            codepoint = first & 0x07U;
            continuation_count = 3U;
        } else {
            return false;
        }
        if (index + continuation_count > length) return false;
        for (size_t part = 0U; part < continuation_count; ++part) {
            const uint8_t next = bytes[index++];
            if ((next & 0xc0U) != 0x80U) return false;
            if (part == 0U) {
                if (first == 0xe0U && next < 0xa0U) return false;
                if (first == 0xedU && next >= 0xa0U) return false;
                if (first == 0xf0U && next < 0x90U) return false;
                if (first == 0xf4U && next >= 0x90U) return false;
            }
            codepoint = (codepoint << 6) | (uint32_t)(next & 0x3fU);
        }
        /* C1 control characters are not suitable for the text preview. */
        if (codepoint >= 0x80U && codepoint <= 0x9fU) return false;
    }
    return true;
}

static size_t sd_build_hex_preview(const uint8_t *bytes, size_t length,
                                   char *output, size_t output_size)
{
    if (output == NULL || output_size == 0U) return 0U;
    output[0] = '\0';
    size_t used = 0U;
    for (size_t offset = 0U; offset < length; offset += WEB_SERVER_SD_HEX_LINE_BYTES) {
        const size_t line_bytes =
            (length - offset) > WEB_SERVER_SD_HEX_LINE_BYTES
                ? WEB_SERVER_SD_HEX_LINE_BYTES : length - offset;
        int written = snprintf(output + used, output_size - used,
                               "%08lx  ", (unsigned long)offset);
        if (written < 0 || (size_t)written >= output_size - used) break;
        used += (size_t)written;

        for (size_t column = 0U; column < WEB_SERVER_SD_HEX_LINE_BYTES; ++column) {
            const char *separator = (column == 8U) ? " " : "";
            if (column < line_bytes) {
                written = snprintf(output + used, output_size - used,
                                   "%s%02x ", separator,
                                   (unsigned)bytes[offset + column]);
            } else {
                written = snprintf(output + used, output_size - used,
                                   "%s   ", separator);
            }
            if (written < 0 || (size_t)written >= output_size - used) {
                output[used] = '\0';
                return used;
            }
            used += (size_t)written;
        }

        written = snprintf(output + used, output_size - used, " |");
        if (written < 0 || (size_t)written >= output_size - used) break;
        used += (size_t)written;
        for (size_t column = 0U; column < line_bytes; ++column) {
            const uint8_t value = bytes[offset + column];
            const char printable = (value >= 0x20U && value <= 0x7eU)
                                       ? (char)value : '.';
            if (used + 1U >= output_size) break;
            output[used++] = printable;
        }
        if (used + 3U >= output_size) break;
        output[used++] = '|';
        output[used++] = '\n';
        output[used] = '\0';
    }
    return used;
}

static esp_err_t files_read_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_session(request) != ESP_OK) return ESP_OK;

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (!sd_card_is_mounted()) {
        httpd_resp_set_status(request, "409 Conflict");
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_sendstr(request,
                                  "{\"available\":false,\"reason\":\"not_mounted\"}");
    }

    char relative_path[128] = {0};
    if (sd_get_relative_path_from_query(request, relative_path,
                                        sizeof(relative_path)) != ESP_OK ||
        !sd_relative_path_is_safe(relative_path) || relative_path[0] == '\0') {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "A valid relative SD-card file path is required.");
    }

    char full_path[160] = {0};
    const int full_length = snprintf(full_path, sizeof(full_path),
                                     "/sdcard/%s", relative_path);
    if (full_length < 0 || (size_t)full_length >= sizeof(full_path)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "The requested file path is too long.");
    }

    esp_err_t error = storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "The SD card is busy.");
    }
    struct stat info = {0};
    if (stat(full_path, &info) != 0 || S_ISDIR(info.st_mode)) {
        storage_manager_sd_io_unlock();
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
                                   "The requested file was not found.");
    }
    if ((uint64_t)info.st_size > WEB_SERVER_SD_PREVIEW_MAX_BYTES) {
        storage_manager_sd_io_unlock();
        httpd_resp_set_status(request, "413 Payload Too Large");
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        char response[160];
        (void)snprintf(
            response, sizeof(response),
            "{\"available\":false,\"reason\":\"preview_too_large\","
            "\"size_bytes\":%llu,\"max_preview_bytes\":%llu}",
            (unsigned long long)info.st_size,
            (unsigned long long)WEB_SERVER_SD_PREVIEW_MAX_BYTES);
        return httpd_resp_sendstr(request, response);
    }

    FILE *file = fopen(full_path, "rb");
    if (file == NULL) {
        storage_manager_sd_io_unlock();
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "The requested file could not be opened.");
    }

    char content[WEB_SERVER_SD_PREVIEW_BYTES + 1U] = {0};
    const size_t bytes_read = fread(content, 1U, WEB_SERVER_SD_PREVIEW_BYTES, file);
    const bool read_failed = ferror(file) != 0;
    const int close_result = fclose(file);
    storage_manager_sd_io_unlock();
    if (read_failed || close_result != 0) {
        memset(content, 0, sizeof(content));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "The requested file could not be read.");
    }

    const bool binary = !sd_preview_is_printable_utf8(
        (const uint8_t *)content, bytes_read);
    char hex_preview[WEB_SERVER_SD_HEX_PREVIEW_BYTES * 6U + 128U] = {0};
    const char *preview = content;
    size_t preview_length = bytes_read;
    const char *preview_mode = "text";
    bool preview_truncated = (uint64_t)bytes_read < (uint64_t)info.st_size;
    if (binary) {
        const size_t hex_bytes = bytes_read > WEB_SERVER_SD_HEX_PREVIEW_BYTES
                                     ? WEB_SERVER_SD_HEX_PREVIEW_BYTES : bytes_read;
        preview_length = sd_build_hex_preview(
            (const uint8_t *)content, hex_bytes, hex_preview, sizeof(hex_preview));
        preview = hex_preview;
        preview_mode = "hex";
        preview_truncated = hex_bytes < (uint64_t)info.st_size;
    }

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");

    const char *display_name = strrchr(relative_path, '/') != NULL
        ? strrchr(relative_path, '/') + 1 : relative_path;
    char header[192] = {0};
    const int header_length = snprintf(
        header, sizeof(header), "{\"available\":true,\"name\":\"");
    if (header_length < 0 || (size_t)header_length >= sizeof(header)) {
        memset(content, 0, sizeof(content));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "File preview response exceeded its buffer.");
    }

    error = httpd_resp_send_chunk(request, header, header_length);
    if (error == ESP_OK) {
        error = send_json_escaped_stream(request, display_name, strlen(display_name));
    }
    char metadata[128] = {0};
    const int metadata_length = snprintf(
        metadata, sizeof(metadata),
        "\",\"size_bytes\":%llu,\"binary\":%s,"
        "\"preview_mode\":\"%s\",\"truncated\":%s,\"preview\":\"",
        (unsigned long long)info.st_size,
        binary ? "true" : "false", preview_mode,
        preview_truncated ? "true" : "false");
    if (metadata_length < 0 || (size_t)metadata_length >= sizeof(metadata)) {
        memset(content, 0, sizeof(content));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "File preview response exceeded its buffer.");
    }
    if (error == ESP_OK) error = httpd_resp_send_chunk(request, metadata, metadata_length);
    if (error == ESP_OK) {
        error = send_json_escaped_stream(request, preview, preview_length);
    }
    if (error == ESP_OK) error = httpd_resp_send_chunk(request, "\"}", 2);
    if (error == ESP_OK) error = httpd_resp_send_chunk(request, NULL, 0);
    memset(content, 0, sizeof(content));
    memset(hex_preview, 0, sizeof(hex_preview));
    return error;
#else
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request,
                              "{\"available\":false,\"reason\":\"disabled\"}");
#endif
}

/*
 * SD-card download is streamed from the card in bounded chunks. This route
 * permits authenticated reads; only future mutation routes may edit files,
 * and those must independently require Owner/Co-owner/Admin authorization.
 */
static esp_err_t files_download_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_session(request) != ESP_OK) return ESP_OK;

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (!sd_card_is_mounted()) {
        httpd_resp_set_status(request, "409 Conflict");
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_sendstr(request,
                                  "{\"available\":false,\"reason\":\"not_mounted\"}");
    }

    char relative_path[128] = {0};
    if (sd_get_relative_path_from_query(request, relative_path,
                                        sizeof(relative_path)) != ESP_OK ||
        !sd_relative_path_is_safe(relative_path) || relative_path[0] == '\0') {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "A valid relative SD-card file path is required.");
    }

    char full_path[160] = {0};
    const int full_length = snprintf(full_path, sizeof(full_path),
                                     "/sdcard/%s", relative_path);
    if (full_length < 0 || (size_t)full_length >= sizeof(full_path)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "The requested file path is too long.");
    }

    struct stat info = {0};
    if (sd_web_stat(full_path, &info) != 0 || !S_ISREG(info.st_mode)) {
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
                                   "The requested regular file was not found.");
    }
    if (info.st_size < 0 ||
        (uint64_t)info.st_size > WEB_SERVER_SD_TRANSFER_MAX_BYTES) {
        httpd_resp_set_status(request, "413 Payload Too Large");
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        char response[160] = {0};
        (void)snprintf(
            response, sizeof(response),
            "{\"available\":false,\"reason\":\"download_too_large\","
            "\"size_bytes\":%llu,\"max_transfer_bytes\":%llu}",
            (unsigned long long)(info.st_size < 0 ? 0 : info.st_size),
            (unsigned long long)WEB_SERVER_SD_TRANSFER_MAX_BYTES);
        return httpd_resp_sendstr(request, response);
    }

    FILE *file = sd_web_fopen(full_path, "rb");
    if (file == NULL) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "The requested file could not be opened.");
    }

    const char *file_name = strrchr(relative_path, '/');
    file_name = file_name != NULL ? file_name + 1 : relative_path;
    char disposition[192] = {0};
    const int disposition_length = snprintf(
        disposition, sizeof(disposition),
        "attachment; filename=\"%s\"", file_name);
    if (disposition_length < 0 ||
        (size_t)disposition_length >= sizeof(disposition)) {
        sd_web_fclose(file);
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "The requested filename is too long.");
    }

    httpd_resp_set_type(request, "application/octet-stream");
    httpd_resp_set_hdr(request, "Content-Disposition", disposition);
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");

    uint8_t chunk[WEB_SERVER_SD_TRANSFER_CHUNK] = {0};
    uint64_t remaining = (uint64_t)info.st_size;
    esp_err_t error = ESP_OK;
    while (remaining > 0U && error == ESP_OK) {
        const size_t requested = remaining > sizeof(chunk)
            ? sizeof(chunk) : (size_t)remaining;
        bool read_failed = false;
        const size_t received = sd_web_fread(file, chunk, requested, &read_failed);
        if (received == 0U) {
            ESP_LOGW(TAG, "SD download ended before the initial file size (%llu bytes remain)",
                     (unsigned long long)remaining);
            error = ESP_FAIL;
            break;
        }
        error = httpd_resp_send_chunk(request, (const char *)chunk,
                                      (ssize_t)received);
        remaining -= received;
        if (received < requested && read_failed) {
            ESP_LOGW(TAG, "SD download read error for %s", relative_path);
            error = ESP_FAIL;
        }
    }

    memset(chunk, 0, sizeof(chunk));
    sd_web_fclose(file);
    if (error == ESP_OK && remaining == 0U) {
        error = httpd_resp_send_chunk(request, NULL, 0);
    }
    return error;
#else
    httpd_resp_set_status(request, "501 Not Implemented");
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_sendstr(request,
                              "{\"available\":false,\"reason\":\"disabled\"}");
#endif
}

/*
 * SD uploads are deliberately create-only: a target that already exists is
 * never overwritten. The request body is received and written in fixed-size
 * chunks to a temporary file in the same directory, then renamed only after
 * every byte has arrived and the file has been flushed and closed.
 */
static esp_err_t files_upload_send_error(httpd_req_t *request,
                                         const char *status,
                                         const char *reason)
{
    /* This helper intentionally returns ESP_FAIL after sending an error when
     * the request body may remain unread. Keep the real rejection reason in
     * the application log; ESP-IDF's generic httpd_uri warning alone is not
     * enough to diagnose an upload failure. */
    ESP_LOGW(TAG, "SD upload rejected: HTTP %s (%s)", status, reason);

    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    char response[128] = {0};
    const int length = snprintf(response, sizeof(response),
                                "{\"available\":false,\"reason\":\"%s\"}",
                                reason);
    if (length < 0 || (size_t)length >= sizeof(response)) {
        (void)httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                  "Could not build upload error response.");
        return ESP_FAIL;
    }
    const esp_err_t send_error = httpd_resp_sendstr(request, response);
    /* Closing the request session avoids draining an untrusted, potentially
     * large upload body after rejecting the request. */
    return send_error == ESP_OK ? ESP_FAIL : send_error;
}

static esp_err_t files_upload_handler(httpd_req_t *request)
{
    track_http_client(request);
    if ((uint64_t)request->content_len > WEB_SERVER_SD_TRANSFER_MAX_BYTES) {
        return files_upload_send_error(request, "413 Payload Too Large",
                                       "upload_too_large");
    }
    const esp_err_t auth_error = web_auth_require_admin_session(request);
    if (auth_error != ESP_OK) {
        ESP_LOGW(TAG,
                 "SD upload rejected: authorization failed "
                 "(authenticated=%s administrator=%s error=%s)",
                 web_auth_request_authenticated(request) ? "yes" : "no",
                 web_auth_request_is_admin(request) ? "yes" : "no",
                 esp_err_to_name(auth_error));
        return ESP_FAIL;
    }
    if (!web_auth_origin_is_same_site(request)) {
        ESP_LOGW(TAG,
                 "SD upload rejected: Origin/Host same-origin validation failed");
        return files_upload_send_error(request, "403 Forbidden",
                                       "same_origin_required");
    }

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (!sd_card_is_mounted()) {
        return files_upload_send_error(request, "409 Conflict", "not_mounted");
    }

    char relative_path[128] = {0};
    const size_t query_length = httpd_req_get_url_query_len(request);
    char query[400] = {0};
    char encoded_path[384] = {0};
    esp_err_t query_result = ESP_ERR_NOT_FOUND;
    esp_err_t path_result = ESP_ERR_NOT_FOUND;
    bool path_is_safe = false;

    if (query_length > 0U && query_length < sizeof(query)) {
        query_result = httpd_req_get_url_query_str(request, query,
                                                   sizeof(query));
        if (query_result == ESP_OK) {
            path_result = httpd_query_key_value(query, "path", encoded_path,
                                                sizeof(encoded_path));
            if (path_result == ESP_OK) {
                path_result = sd_decode_url_component(
                    encoded_path, relative_path, sizeof(relative_path));
            }
            if (path_result == ESP_OK) {
                path_is_safe = sd_relative_path_is_safe(relative_path) &&
                               relative_path[0] != '\0';
            }
        }
    } else if (query_length >= sizeof(query)) {
        query_result = ESP_ERR_INVALID_SIZE;
    }

    if (query_result != ESP_OK || path_result != ESP_OK || !path_is_safe) {
        ESP_LOGW(TAG,
                 "SD upload rejected: query_len=%u query_result=%s "
                 "query=\"%s\" path_result=%s path=\"%s\" safe=%s",
                 (unsigned)query_length, esp_err_to_name(query_result), query,
                 esp_err_to_name(path_result), relative_path,
                 path_is_safe ? "yes" : "no");
        return files_upload_send_error(request, "400 Bad Request",
                                       "invalid_path");
    }

    char full_path[160] = {0};
    const int full_length = snprintf(full_path, sizeof(full_path),
                                     "/sdcard/%s", relative_path);
    if (full_length < 0 || (size_t)full_length >= sizeof(full_path)) {
        ESP_LOGW(TAG, "SD upload rejected: full path is too long (%d bytes)",
                 full_length);
        return files_upload_send_error(request, "400 Bad Request",
                                       "invalid_path");
    }

    struct stat target_info = {0};
    if (sd_web_stat(full_path, &target_info) == 0) {
        return files_upload_send_error(request, "409 Conflict", "file_exists");
    }
    if (errno != ENOENT) {
        return files_upload_send_error(request, "500 Internal Server Error",
                                       "target_check_failed");
    }

    char parent_path[160] = {0};
    (void)strlcpy(parent_path, full_path, sizeof(parent_path));
    char *last_separator = strrchr(parent_path, '/');
    if (last_separator == NULL) {
        return files_upload_send_error(request, "400 Bad Request",
                                       "invalid_path");
    }
    *last_separator = '\0';
    struct stat parent_info = {0};
    if (sd_web_stat(parent_path, &parent_info) != 0 ||
        !S_ISDIR(parent_info.st_mode)) {
        return files_upload_send_error(request, "409 Conflict",
                                       "directory_missing");
    }

    char temporary_path[208] = {0};
    const uint32_t nonce = (uint32_t)esp_timer_get_time();
    const int temporary_length = snprintf(
        temporary_path, sizeof(temporary_path),
        "%s/.yotta-upload-%08lx.tmp", parent_path, (unsigned long)nonce);
    if (temporary_length < 0 ||
        (size_t)temporary_length >= sizeof(temporary_path)) {
        return files_upload_send_error(request, "400 Bad Request",
                                       "invalid_path");
    }

    struct stat temporary_info = {0};
    if (sd_web_stat(temporary_path, &temporary_info) == 0) {
        return files_upload_send_error(request, "409 Conflict",
                                       "temporary_path_busy");
    }
    if (errno != ENOENT) {
        return files_upload_send_error(request, "500 Internal Server Error",
                                       "temporary_path_check_failed");
    }

    FILE *file = sd_web_fopen(temporary_path, "wb");
    if (file == NULL) {
        ESP_LOGE(TAG, "Could not create SD upload temporary file: %s",
                 temporary_path);
        return files_upload_send_error(request, "500 Internal Server Error",
                                       "temporary_file_create_failed");
    }

    uint8_t chunk[WEB_SERVER_SD_TRANSFER_CHUNK] = {0};
    size_t remaining = request->content_len;
    unsigned timeout_retries = 0U;
    bool receive_failed = false;
    bool write_failed = false;

    while (remaining > 0U) {
        const size_t requested = remaining > sizeof(chunk)
            ? sizeof(chunk) : remaining;
        const int received = httpd_req_recv(request, (char *)chunk,
                                            (size_t)requested);
        if (received == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeout_retries <= 5U) continue;
            receive_failed = true;
            break;
        }
        if (received <= 0) {
            receive_failed = true;
            break;
        }
        timeout_retries = 0U;

        const size_t written = sd_web_fwrite(chunk, (size_t)received, file);
        if (written != (size_t)received) {
            write_failed = true;
            break;
        }
        remaining -= (size_t)received;
    }

    memset(chunk, 0, sizeof(chunk));
    bool flush_failed = false;
    if (!receive_failed && !write_failed && sd_web_fflush(file) != 0) {
        flush_failed = true;
    }
    if (sd_web_fclose(file) != 0) {
        flush_failed = true;
    }

    if (receive_failed) {
        (void)sd_web_remove(temporary_path);
        ESP_LOGW(TAG, "SD upload body ended early; temporary file removed");
        return ESP_FAIL;
    }
    if (write_failed || flush_failed) {
        (void)sd_web_remove(temporary_path);
        ESP_LOGE(TAG, "SD upload write/flush failed for %s", relative_path);
        return files_upload_send_error(request, "500 Internal Server Error",
                                       "upload_write_failed");
    }

    /* Recheck immediately before rename so an existing destination is never
     * intentionally replaced, even if another local writer created it. */
    if (sd_web_stat(full_path, &target_info) == 0) {
        (void)sd_web_remove(temporary_path);
        return files_upload_send_error(request, "409 Conflict", "file_exists");
    }
    if (errno != ENOENT || sd_web_rename(temporary_path, full_path) != 0) {
        (void)sd_web_remove(temporary_path);
        ESP_LOGE(TAG, "Could not finalize SD upload %s (errno=%d)",
                 relative_path, errno);
        return files_upload_send_error(request, "500 Internal Server Error",
                                       "upload_finalize_failed");
    }

    ESP_LOGI(TAG, "SD upload completed: %s (%u bytes)", relative_path,
             (unsigned)request->content_len);
    httpd_resp_set_status(request, "201 Created");
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    return httpd_resp_sendstr(request,
                              "{\"available\":true,\"uploaded\":true}");
#else
    return files_upload_send_error(request, "501 Not Implemented", "disabled");
#endif
}

static esp_err_t files_manage_send_error(httpd_req_t *request,
                                         const char *status,
                                         const char *reason)
{
    ESP_LOGW(TAG, "SD filesystem operation rejected: HTTP %s (%s)",
             status, reason);
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    char response[144] = {0};
    const int length = snprintf(response, sizeof(response),
                                "{\"available\":false,\"reason\":\"%s\"}",
                                reason);
    if (length < 0 || (size_t)length >= sizeof(response)) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not build filesystem error response.");
    }
    return httpd_resp_sendstr(request, response);
}

/* Privileged SD-card mutations. Folder removal is intentionally non-recursive:
 * rmdir only succeeds for empty folders, preventing accidental tree deletion. */
static esp_err_t files_manage_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (request->content_len != 0) {
        (void)files_manage_send_error(request, "400 Bad Request",
                                      "unexpected_request_body");
        return ESP_FAIL;
    }
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;
    if (!web_auth_origin_is_same_site(request)) {
        return files_manage_send_error(request, "403 Forbidden",
                                       "same_origin_required");
    }

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    if (!sd_card_is_mounted()) {
        return files_manage_send_error(request, "409 Conflict", "not_mounted");
    }

    char query[448] = {0};
    char action[16] = {0};
    char relative_path[128] = {0};
    const size_t query_length = httpd_req_get_url_query_len(request);
    if (query_length == 0U || query_length >= sizeof(query) ||
        httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "action", action, sizeof(action)) != ESP_OK ||
        sd_get_relative_path_from_query(request, relative_path,
                                        sizeof(relative_path)) != ESP_OK ||
        relative_path[0] == '\0' || !sd_relative_path_is_safe(relative_path)) {
        return files_manage_send_error(request, "400 Bad Request",
                                       "invalid_path_or_action");
    }

    const char *leaf_name = strrchr(relative_path, '/');
    leaf_name = leaf_name != NULL ? leaf_name + 1 : relative_path;
    if (strncmp(leaf_name, ".yotta-upload-", 14U) == 0) {
        return files_manage_send_error(request, "409 Conflict",
                                       "reserved_upload_staging_name");
    }

    char full_path[160] = {0};
    const int full_length = snprintf(full_path, sizeof(full_path),
                                     "/sdcard/%s", relative_path);
    if (full_length < 0 || (size_t)full_length >= sizeof(full_path)) {
        return files_manage_send_error(request, "400 Bad Request",
                                       "path_too_long");
    }

    if (strcmp(action, "mkdir") == 0) {
        struct stat target_info = {0};
        if (sd_web_stat(full_path, &target_info) == 0) {
            return files_manage_send_error(request, "409 Conflict",
                                           "entry_exists");
        }
        if (errno != ENOENT) {
            return files_manage_send_error(request, "500 Internal Server Error",
                                           "target_check_failed");
        }

        char parent_path[160] = {0};
        (void)strlcpy(parent_path, full_path, sizeof(parent_path));
        char *separator = strrchr(parent_path, '/');
        if (separator == NULL) {
            return files_manage_send_error(request, "400 Bad Request",
                                           "invalid_path");
        }
        *separator = '\0';
        struct stat parent_info = {0};
        if (sd_web_stat(parent_path, &parent_info) != 0 ||
            !S_ISDIR(parent_info.st_mode)) {
            return files_manage_send_error(request, "409 Conflict",
                                           "directory_missing");
        }
        if (sd_web_mkdir(full_path, 0775) != 0) {
            ESP_LOGE(TAG, "Could not create SD directory %s (errno=%d)",
                     relative_path, errno);
            return files_manage_send_error(
                request, errno == EEXIST ? "409 Conflict" : "500 Internal Server Error",
                errno == EEXIST ? "entry_exists" : "directory_create_failed");
        }

        ESP_LOGI(TAG, "SD directory created: %s", relative_path);
        httpd_resp_set_status(request, "201 Created");
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
        return httpd_resp_sendstr(request,
                                  "{\"available\":true,\"created\":true}");
    }

    if (strcmp(action, "delete") == 0) {
        struct stat target_info = {0};
        if (sd_web_stat(full_path, &target_info) != 0) {
            return files_manage_send_error(
                request, errno == ENOENT ? "404 Not Found" : "500 Internal Server Error",
                errno == ENOENT ? "entry_not_found" : "target_check_failed");
        }

        if (S_ISDIR(target_info.st_mode)) {
            if (sd_web_rmdir(full_path) != 0) {
                const bool not_empty = errno == ENOTEMPTY || errno == EEXIST;
                ESP_LOGW(TAG, "Could not remove SD directory %s (errno=%d)",
                         relative_path, errno);
                return files_manage_send_error(
                    request, not_empty ? "409 Conflict" : "500 Internal Server Error",
                    not_empty ? "directory_not_empty" : "directory_delete_failed");
            }
        } else if (S_ISREG(target_info.st_mode)) {
            if (sd_web_unlink(full_path) != 0) {
                ESP_LOGE(TAG, "Could not delete SD file %s (errno=%d)",
                         relative_path, errno);
                return files_manage_send_error(request, "500 Internal Server Error",
                                               "file_delete_failed");
            }
        } else {
            return files_manage_send_error(request, "409 Conflict",
                                           "unsupported_entry_type");
        }

        ESP_LOGI(TAG, "SD entry deleted: %s", relative_path);
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
        return httpd_resp_sendstr(request,
                                  "{\"available\":true,\"deleted\":true}");
    }

    return files_manage_send_error(request, "400 Bad Request", "unsupported_action");
#else
    return files_manage_send_error(request, "501 Not Implemented", "disabled");
#endif
}

#define WEB_SERVER_NVS_ENTRY_LIMIT 64U
#define WEB_SERVER_NVS_STRING_LIMIT 1024U
#define WEB_SERVER_NVS_PREVIEW_SIZE 512U

static const char *web_nvs_type_name(nvs_type_t type)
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

static uint64_t web_nvs_scalar_size(nvs_type_t type)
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

static int web_nvs_namespace_compare(const void *left, const void *right)
{
    const char *const *a = (const char *const *)left;
    const char *const *b = (const char *const *)right;
    return strcmp(*a, *b);
}

static bool web_nvs_identifier_is_safe(const char *value, size_t max_length)
{
    if (value == NULL || value[0] == '\0') return false;
    const size_t length = strlen(value);
    if (length >= max_length) return false;
    for (size_t i = 0U; i < length; ++i) {
        const unsigned char ch = (unsigned char)value[i];
        const bool allowed =
            (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
        if (!allowed) return false;
    }
    return true;
}

static esp_err_t web_nvs_query_parameter(httpd_req_t *request,
                                         const char *name,
                                         char *value,
                                         size_t value_size)
{
    if (request == NULL || name == NULL || value == NULL || value_size == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    const size_t query_length = httpd_req_get_url_query_len(request);
    if (query_length == 0U || query_length >= 320U) {
        return ESP_ERR_INVALID_SIZE;
    }
    char query[320] = {0};
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, name, value, value_size) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

static void web_nvs_prepare_json(httpd_req_t *request)
{
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
}

static esp_err_t nvs_namespaces_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    nvs_stats_t stats = {0};
    esp_err_t error = nvs_get_stats("nvs", &stats);
    if (error != ESP_OK) {
        ESP_LOGW(TAG, "Could not read NVS statistics: %s", esp_err_to_name(error));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "NVS statistics are unavailable.");
    }

    char namespaces[WEB_SERVER_NVS_ENTRY_LIMIT][NVS_NS_NAME_MAX_SIZE] = {{0}};
    char *namespace_sort[WEB_SERVER_NVS_ENTRY_LIMIT] = {0};
    size_t count = 0U;
    bool truncated = false;
    nvs_iterator_t iterator = NULL;
    error = nvs_entry_find("nvs", NULL, NVS_TYPE_ANY, &iterator);
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        error = ESP_OK;
    }

    while (error == ESP_OK && iterator != NULL) {
        nvs_entry_info_t info = {0};
        error = nvs_entry_info(iterator, &info);
        if (error != ESP_OK) break;

        bool found = false;
        for (size_t i = 0U; i < count; ++i) {
            if (strcmp(namespaces[i], info.namespace_name) == 0) {
                found = true;
                break;
            }
        }
        if (!found) {
            if (count >= WEB_SERVER_NVS_ENTRY_LIMIT) {
                truncated = true;
                break;
            }
            (void)strlcpy(namespaces[count], info.namespace_name,
                          sizeof(namespaces[count]));
            count++;
        }

        error = nvs_entry_next(&iterator);
        if (error == ESP_ERR_NVS_NOT_FOUND) error = ESP_OK;
    }
    nvs_release_iterator(iterator);
    if (error != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not enumerate NVS namespaces.");
    }

    for (size_t i = 0U; i < count; ++i) {
        namespace_sort[i] = namespaces[i];
    }
    qsort(namespace_sort, count, sizeof(namespace_sort[0]),
          web_nvs_namespace_compare);

    web_nvs_prepare_json(request);
    char header[256] = {0};
    const int header_length = snprintf(
        header, sizeof(header),
        "{\"available\":true,\"kind\":\"namespaces\","
        "\"count\":%u,"
        "\"stats\":{\"used_entries\":%u,\"free_entries\":%u,"
        "\"available_entries\":%u,\"total_entries\":%u,"
        "\"namespace_count\":%u},\"items\":[",
        (unsigned)count,
        (unsigned)stats.used_entries, (unsigned)stats.free_entries,
        (unsigned)stats.available_entries, (unsigned)stats.total_entries,
        (unsigned)stats.namespace_count);
    if (header_length < 0 || (size_t)header_length >= sizeof(header)) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "NVS response is too large.");
    }

    error = httpd_resp_send_chunk(request, header, header_length);
    for (size_t i = 0U; error == ESP_OK && i < count; ++i) {
        char escaped_name[(NVS_NS_NAME_MAX_SIZE * 6U) + 1U] = {0};
        char item[160] = {0};
        json_escape_string(namespace_sort[i], escaped_name, sizeof(escaped_name));
        const int item_length = snprintf(
            item, sizeof(item), "%s{\"name\":\"%s\",\"type\":\"namespace\"}",
            i == 0U ? "" : ",", escaped_name);
        if (item_length < 0 || (size_t)item_length >= sizeof(item)) {
            error = ESP_FAIL;
            break;
        }
        error = httpd_resp_send_chunk(request, item, item_length);
    }

    if (error == ESP_OK) {
        char closing[64] = {0};
        const int closing_length = snprintf(
            closing, sizeof(closing), "],\"truncated\":%s}",
            truncated ? "true" : "false");
        error = (closing_length > 0 && (size_t)closing_length < sizeof(closing))
                    ? httpd_resp_send_chunk(request, closing, closing_length)
                    : ESP_FAIL;
    }
    if (error == ESP_OK) error = httpd_resp_send_chunk(request, NULL, 0);
    return error;
}

static esp_err_t nvs_keys_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    char namespace_name[NVS_NS_NAME_MAX_SIZE] = {0};
    if (web_nvs_query_parameter(request, "namespace",
                                namespace_name, sizeof(namespace_name)) != ESP_OK ||
        !web_nvs_identifier_is_safe(namespace_name, sizeof(namespace_name))) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "A valid NVS namespace is required.");
    }

    nvs_handle_t handle = 0;
    esp_err_t error = nvs_open_from_partition("nvs", namespace_name,
                                               NVS_READONLY, &handle);
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
                                   "The NVS namespace was not found.");
    }
    if (error != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "The NVS namespace could not be opened.");
    }

    nvs_iterator_t iterator = NULL;
    error = nvs_entry_find("nvs", namespace_name, NVS_TYPE_ANY, &iterator);
    if (error == ESP_ERR_NVS_NOT_FOUND) error = ESP_OK;

    web_nvs_prepare_json(request);
    char escaped_namespace[(NVS_NS_NAME_MAX_SIZE * 6U) + 1U] = {0};
    char header[192] = {0};
    json_escape_string(namespace_name, escaped_namespace,
                       sizeof(escaped_namespace));
    const int header_length = snprintf(
        header, sizeof(header),
        "{\"available\":true,\"kind\":\"keys\","
        "\"namespace\":\"%s\",\"items\":[",
        escaped_namespace);
    if (header_length < 0 || (size_t)header_length >= sizeof(header)) {
        nvs_release_iterator(iterator);
        nvs_close(handle);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "NVS response is too large.");
    }

    esp_err_t send_error = httpd_resp_send_chunk(request, header, header_length);
    size_t count = 0U;
    bool truncated = false;
    while (error == ESP_OK && iterator != NULL &&
           send_error == ESP_OK) {
        nvs_entry_info_t info = {0};
        error = nvs_entry_info(iterator, &info);
        if (error != ESP_OK) break;
        if (count >= WEB_SERVER_NVS_ENTRY_LIMIT) {
            truncated = true;
            break;
        }

        uint64_t size_bytes = web_nvs_scalar_size(info.type);
        if (info.type == NVS_TYPE_STR) {
            size_t required = 0U;
            if (nvs_get_str(handle, info.key, NULL, &required) == ESP_OK) {
                size_bytes = required > 0U ? required - 1U : 0U;
            }
        } else if (info.type == NVS_TYPE_BLOB) {
            size_t required = 0U;
            if (nvs_get_blob(handle, info.key, NULL, &required) == ESP_OK) {
                size_bytes = required;
            }
        }

        char escaped_name[(NVS_KEY_NAME_MAX_SIZE * 6U) + 1U] = {0};
        char item[192] = {0};
        json_escape_string(info.key, escaped_name, sizeof(escaped_name));
        const int item_length = snprintf(
            item, sizeof(item),
            "%s{\"name\":\"%s\",\"type\":\"%s\",\"size_bytes\":%llu}",
            count == 0U ? "" : ",", escaped_name, web_nvs_type_name(info.type),
            (unsigned long long)size_bytes);
        if (item_length < 0 || (size_t)item_length >= sizeof(item)) {
            send_error = ESP_FAIL;
            break;
        }
        send_error = httpd_resp_send_chunk(request, item, item_length);
        if (send_error == ESP_OK) count++;

        error = nvs_entry_next(&iterator);
        if (error == ESP_ERR_NVS_NOT_FOUND) error = ESP_OK;
    }
    nvs_release_iterator(iterator);
    nvs_close(handle);

    if (error != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not enumerate NVS keys.");
    }
    if (send_error == ESP_OK) {
        char closing[96] = {0};
        const int closing_length = snprintf(
            closing, sizeof(closing),
            "],\"count\":%u,\"truncated\":%s}",
            (unsigned)count, truncated ? "true" : "false");
        send_error = (closing_length > 0 && (size_t)closing_length < sizeof(closing))
                         ? httpd_resp_send_chunk(request, closing, closing_length)
                         : ESP_FAIL;
    }
    if (send_error == ESP_OK) send_error = httpd_resp_send_chunk(request, NULL, 0);
    return send_error;
}

static esp_err_t nvs_value_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    char namespace_name[NVS_NS_NAME_MAX_SIZE] = {0};
    char key[NVS_KEY_NAME_MAX_SIZE] = {0};
    if (web_nvs_query_parameter(request, "namespace",
                                namespace_name, sizeof(namespace_name)) != ESP_OK ||
        web_nvs_query_parameter(request, "key", key, sizeof(key)) != ESP_OK ||
        !web_nvs_identifier_is_safe(namespace_name, sizeof(namespace_name)) ||
        !web_nvs_identifier_is_safe(key, sizeof(key))) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "A valid namespace and key are required.");
    }

    nvs_iterator_t iterator = NULL;
    esp_err_t error = nvs_entry_find("nvs", namespace_name,
                                     NVS_TYPE_ANY, &iterator);
    if (error == ESP_ERR_NVS_NOT_FOUND) error = ESP_OK;
    nvs_type_t value_type = NVS_TYPE_ANY;
    bool found = false;
    while (error == ESP_OK && iterator != NULL) {
        nvs_entry_info_t info = {0};
        error = nvs_entry_info(iterator, &info);
        if (error != ESP_OK) break;
        if (strcmp(info.key, key) == 0) {
            value_type = info.type;
            found = true;
            break;
        }
        error = nvs_entry_next(&iterator);
        if (error == ESP_ERR_NVS_NOT_FOUND) error = ESP_OK;
    }
    nvs_release_iterator(iterator);
    if (error != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not inspect the NVS key.");
    }
    if (!found) {
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
                                   "The NVS key was not found.");
    }

    nvs_handle_t handle = 0;
    error = nvs_open_from_partition("nvs", namespace_name,
                                    NVS_READONLY, &handle);
    if (error != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "The NVS namespace could not be opened.");
    }

    char value[WEB_SERVER_NVS_PREVIEW_SIZE] = {0};
    uint64_t stored_size = web_nvs_scalar_size(value_type);
    char *string_value = NULL;
    size_t string_value_size = 0U;
    switch (value_type) {
    case NVS_TYPE_U8: {
        uint8_t v = 0U; error = nvs_get_u8(handle, key, &v);
        if (error == ESP_OK) (void)snprintf(value, sizeof(value), "%u", (unsigned)v);
        break;
    }
    case NVS_TYPE_I8: {
        int8_t v = 0; error = nvs_get_i8(handle, key, &v);
        if (error == ESP_OK) (void)snprintf(value, sizeof(value), "%d", (int)v);
        break;
    }
    case NVS_TYPE_U16: {
        uint16_t v = 0U; error = nvs_get_u16(handle, key, &v);
        if (error == ESP_OK) (void)snprintf(value, sizeof(value), "%u", (unsigned)v);
        break;
    }
    case NVS_TYPE_I16: {
        int16_t v = 0; error = nvs_get_i16(handle, key, &v);
        if (error == ESP_OK) (void)snprintf(value, sizeof(value), "%d", (int)v);
        break;
    }
    case NVS_TYPE_U32: {
        uint32_t v = 0U; error = nvs_get_u32(handle, key, &v);
        if (error == ESP_OK) (void)snprintf(value, sizeof(value), "%lu", (unsigned long)v);
        break;
    }
    case NVS_TYPE_I32: {
        int32_t v = 0; error = nvs_get_i32(handle, key, &v);
        if (error == ESP_OK) (void)snprintf(value, sizeof(value), "%ld", (long)v);
        break;
    }
    case NVS_TYPE_U64: {
        uint64_t v = 0U; error = nvs_get_u64(handle, key, &v);
        if (error == ESP_OK) (void)snprintf(value, sizeof(value), "%llu", (unsigned long long)v);
        break;
    }
    case NVS_TYPE_I64: {
        int64_t v = 0; error = nvs_get_i64(handle, key, &v);
        if (error == ESP_OK) (void)snprintf(value, sizeof(value), "%lld", (long long)v);
        break;
    }
    case NVS_TYPE_FLOAT: {
        float v = 0.0f; error = nvs_get_float(handle, key, &v);
        if (error == ESP_OK) (void)snprintf(value, sizeof(value), "%.7g", (double)v);
        break;
    }
    case NVS_TYPE_DOUBLE: {
        double v = 0.0; error = nvs_get_double(handle, key, &v);
        if (error == ESP_OK) (void)snprintf(value, sizeof(value), "%.12g", v);
        break;
    }
    case NVS_TYPE_STR: {
        size_t required = 0U;
        error = nvs_get_str(handle, key, NULL, &required);
        if (error == ESP_OK) {
            stored_size = required > 0U ? required - 1U : 0U;
            if (required > WEB_SERVER_NVS_STRING_LIMIT) {
                (void)snprintf(value, sizeof(value),
                               "String is %llu bytes; preview limit is %u bytes.",
                               (unsigned long long)stored_size,
                               (unsigned)WEB_SERVER_NVS_STRING_LIMIT);
            } else if (required > 0U) {
                string_value = (char *)calloc(required, sizeof(char));
                if (string_value == NULL) {
                    error = ESP_ERR_NO_MEM;
                } else {
                    string_value_size = required;
                    error = nvs_get_str(handle, key, string_value, &required);
                    if (error == ESP_OK) {
                        (void)strlcpy(value, string_value, sizeof(value));
                        if (strlen(string_value) >= sizeof(value)) {
                            const size_t used = sizeof(value) - 1U;
                            memcpy(value + used - 3U, "...", 3U);
                            value[used] = '\0';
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
            stored_size = required;
            (void)snprintf(value, sizeof(value),
                           "Binary blob (%llu bytes); contents are not previewed.",
                           (unsigned long long)required);
        }
        break;
    }
    default:
        error = ESP_ERR_NOT_SUPPORTED;
        (void)snprintf(value, sizeof(value), "Unsupported NVS type.");
        break;
    }

    if (string_value != NULL) {
        memset(string_value, 0, string_value_size);
        free(string_value);
    }
    nvs_close(handle);
    if (error != ESP_OK) {
        memset(value, 0, sizeof(value));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not read the NVS value.");
    }

    char escaped_namespace[(NVS_NS_NAME_MAX_SIZE * 6U) + 1U] = {0};
    char escaped_key[(NVS_KEY_NAME_MAX_SIZE * 6U) + 1U] = {0};
    const size_t escaped_value_size = (WEB_SERVER_NVS_PREVIEW_SIZE * 6U) + 1U;
    char *escaped_value = web_server_alloc_buffer(escaped_value_size);
    char response_header[384] = {0};
    if (escaped_value == NULL) {
        memset(value, 0, sizeof(value));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Not enough memory for the NVS value response.");
    }
    json_escape_string(namespace_name, escaped_namespace, sizeof(escaped_namespace));
    json_escape_string(key, escaped_key, sizeof(escaped_key));
    json_escape_string(value, escaped_value, escaped_value_size);
    const int header_length = snprintf(
        response_header, sizeof(response_header),
        "{\"available\":true,\"namespace\":\"%s\","
        "\"key\":\"%s\",\"type\":\"%s\","
        "\"size_bytes\":%llu,\"value\":\"",
        escaped_namespace, escaped_key, web_nvs_type_name(value_type),
        (unsigned long long)stored_size);
    memset(value, 0, sizeof(value));
    if (header_length < 0 || (size_t)header_length >= sizeof(response_header)) {
        memset(escaped_value, 0, escaped_value_size);
        heap_caps_free(escaped_value);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "NVS value response header exceeded its buffer.");
    }

    web_nvs_prepare_json(request);
    error = httpd_resp_send_chunk(request, response_header, header_length);
    if (error == ESP_OK) {
        error = httpd_resp_send_chunk(request, escaped_value,
                                      (ssize_t)strlen(escaped_value));
    }
    if (error == ESP_OK) error = httpd_resp_send_chunk(request, "\"}", 2);
    memset(escaped_value, 0, escaped_value_size);
    heap_caps_free(escaped_value);
    if (error == ESP_OK) error = httpd_resp_send_chunk(request, NULL, 0);
    return error;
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

    bool output_changed = false;
    const esp_err_t error = web_server_set_output_with_result(
        value == '1', &output_changed);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not change board output: %s",
                 esp_err_to_name(error));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "GPIO update failed.");
    }

    return status_send_response(request, output_changed);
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

static void remove_tracked_client_session(uint32_t session_id)
{
    if (session_id == 0U) return;
    portENTER_CRITICAL(&s_clients_lock);
    for (size_t index = 0U; index < WEB_SERVER_CLIENT_LIMIT; ++index) {
        if (s_clients[index].authenticated &&
            s_clients[index].session_id == session_id) {
            memset(&s_clients[index], 0, sizeof(s_clients[index]));
        }
    }
    portEXIT_CRITICAL(&s_clients_lock);
}

static esp_err_t auth_logout_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    const uint32_t session_id = web_auth_peek_session_id(request);
    const esp_err_t result = web_auth_logout_handler(request);
    if (result == ESP_OK) {
        /* Logout has invalidated the cookie's session. Remove the authenticated
         * monitor row before recording this same browser as a guest again. */
        remove_tracked_client_session(session_id);
        track_http_client(request);
    }
    return result;
}

static esp_err_t auth_users_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    return web_auth_users_handler(request);
}

static esp_err_t auth_user_create_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    return web_auth_user_create_handler(request);
}

static esp_err_t auth_user_delete_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    const esp_err_t result = web_auth_user_delete_handler(request);
    prune_revoked_client_sessions();
    return result;
}

static esp_err_t auth_user_password_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    const esp_err_t result = web_auth_user_password_handler(request);
    prune_revoked_client_sessions();
    return result;
}

static esp_err_t auth_user_role_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    const esp_err_t result = web_auth_user_role_handler(request);
    prune_revoked_client_sessions();
    return result;
}

static esp_err_t auth_admin_credentials_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    const esp_err_t result = web_auth_admin_credentials_handler(request);
    prune_revoked_client_sessions();
    track_http_client(request);
    return result;
}

static esp_err_t auth_nvs_pin_tracked_handler(httpd_req_t *request)
{
    track_http_client(request);
    return web_auth_nvs_pin_handler(request);
}

static bool client_action_read_id(httpd_req_t *request, uint32_t *value)
{
    if (request == NULL || value == NULL || request->content_len < 1 ||
        request->content_len > 10) {
        return false;
    }

    char body[11] = {0};
    size_t received_total = 0U;
    const size_t expected = (size_t)request->content_len;
    while (received_total < expected) {
        const int received = httpd_req_recv(
            request, body + received_total, (size_t)(expected - received_total));
        if (received <= 0) return false;
        received_total += (size_t)received;
    }
    body[received_total] = '\0';
    for (size_t index = 0U; index < received_total; ++index) {
        if (body[index] < '0' || body[index] > '9') return false;
    }

    char *end = NULL;
    const unsigned long parsed = strtoul(body, &end, 10);
    if (end == body || end == NULL || *end != '\0' || parsed == 0UL ||
        parsed > UINT32_MAX) {
        return false;
    }
    *value = (uint32_t)parsed;
    return true;
}

static esp_err_t visitor_nudge_status_get_handler(httpd_req_t *request)
{
    bool rate_limited = false;
    const uint32_t visitor_id = track_http_client_ex(
        request, true, &rate_limited);
    if (rate_limited) {
        httpd_resp_set_status(request, "429 Too Many Requests");
        httpd_resp_set_hdr(request, "Retry-After", "3");
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_sendstr(
            request, "{\"visitor\":true,\"rate_limited\":true}");
    }

    const uint32_t sequence = get_visitor_nudge_sequence(visitor_id);
    char response[112];
    (void)snprintf(response, sizeof(response),
                   "{\"visitor\":%s,\"visitor_id\":%lu,\"sequence\":%lu}",
                   visitor_id != 0U ? "true" : "false",
                   (unsigned long)visitor_id, (unsigned long)sequence);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    return httpd_resp_sendstr(request, response);
}

static esp_err_t clients_nudge_post_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }

    uint32_t visitor_id = 0U;
    if (!client_action_read_id(request, &visitor_id)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "A valid visitor ID is required.");
    }

    const esp_err_t result = web_server_nudge_visitor(visitor_id);
    if (result == ESP_ERR_NOT_FOUND) {
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
                                   "The visitor is no longer active.");
    }
    if (result != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "The visitor could not be notified.");
    }

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, "{\"ok\":true}");
}

static esp_err_t clients_revoke_post_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }

    uint32_t session_id = 0U;
    if (!client_action_read_id(request, &session_id)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "A valid session ID is required.");
    }

    const uint32_t current_session_id = web_auth_peek_session_id(request);
    if (session_id == current_session_id &&
        !web_auth_peek_is_owner(request)) {
        httpd_resp_set_status(request, "409 Conflict");
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_sendstr(
            request,
            "{\"ok\":false,\"error\":\"current_session_protected\"}");
    }

    const esp_err_t permission =
        web_auth_can_revoke_session(request, session_id);
    if (permission == ESP_ERR_NOT_FOUND) {
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
                                   "The selected session is no longer active.");
    }
    if (permission != ESP_OK) {
        httpd_resp_set_status(request, "403 Forbidden");
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_sendstr(
            request,
            "{\"ok\":false,\"error\":\"session_revoke_forbidden\"}");
    }

    const esp_err_t result = revoke_client_session_in_httpd(session_id);
    if (result == ESP_ERR_NOT_FOUND) {
        return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
                                   "The selected session is no longer active.");
    }
    if (result != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "The selected session could not be revoked.");
    }

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, "{\"ok\":true}");
}

#define WEB_TERMINAL_LOG_BATCH_MAX 24U
#define WEB_TERMINAL_LOG_ESCAPED_SIZE ((TERMINAL_LOG_ENTRY_TEXT_MAX * 6U) + 1U)
#define WEB_TERMINAL_LOG_RESPONSE_SIZE \
    (WEB_TERMINAL_LOG_BATCH_MAX * (WEB_TERMINAL_LOG_ESCAPED_SIZE + 112U) + 256U)

typedef struct {
    terminal_log_entry_t entries[WEB_TERMINAL_LOG_BATCH_MAX];
    char escaped[WEB_TERMINAL_LOG_ESCAPED_SIZE];
    char response[WEB_TERMINAL_LOG_RESPONSE_SIZE];
} web_terminal_logs_workspace_t;

typedef struct {
    char output[TERMINAL_COMMAND_WEB_OUTPUT_MAX];
    char escaped[(TERMINAL_COMMAND_WEB_OUTPUT_MAX * 6U) + 1U];
    char response[(TERMINAL_COMMAND_WEB_OUTPUT_MAX * 6U) + 192U];
} web_terminal_command_workspace_t;

static bool terminal_read_query_u32(httpd_req_t *request,
                                    const char *key,
                                    uint32_t default_value,
                                    uint32_t *value)
{
    if (request == NULL || key == NULL || value == NULL) return false;
    *value = default_value;

    char query[96] = {0};
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK) {
        return true;
    }

    char text[16] = {0};
    if (httpd_query_key_value(query, key, text, sizeof(text)) != ESP_OK) {
        return true;
    }
    if (text[0] == '\0') return false;

    for (size_t index = 0U; text[index] != '\0'; ++index) {
        if (text[index] < '0' || text[index] > '9') return false;
    }

    char *end = NULL;
    const unsigned long parsed = strtoul(text, &end, 10);
    if (end == text || end == NULL || *end != '\0' ||
        parsed > UINT32_MAX) {
        return false;
    }
    *value = (uint32_t)parsed;
    return true;
}

static esp_err_t terminal_service_unavailable(httpd_req_t *request,
                                                const char *message)
{
    httpd_resp_set_status(request, "503 Service Unavailable");
    httpd_resp_set_type(request, "text/plain");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, message);
}

static esp_err_t terminal_logs_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    uint32_t after_sequence = 0U;
    uint32_t limit_value = 20U;
    if (!terminal_read_query_u32(request, "after", 0U, &after_sequence) ||
        !terminal_read_query_u32(request, "limit", 20U, &limit_value)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "Invalid log cursor or batch size.");
    }
    if (limit_value == 0U) limit_value = 1U;
    if (limit_value > WEB_TERMINAL_LOG_BATCH_MAX) {
        limit_value = WEB_TERMINAL_LOG_BATCH_MAX;
    }

    web_terminal_logs_workspace_t *workspace =
        web_server_alloc_buffer(sizeof(*workspace));
    if (workspace == NULL) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Not enough memory for the log response.");
    }

    size_t count = 0U;
    uint32_t latest_sequence = 0U;
    bool dropped = false;
    const esp_err_t read_error = terminal_log_read_since(
        after_sequence, workspace->entries, limit_value, &count,
        &latest_sequence, &dropped);
    if (read_error != ESP_OK) {
        heap_caps_free(workspace);
        return terminal_service_unavailable(
            request, "Application log capture is unavailable.");
    }

    size_t used = (size_t)snprintf(
        workspace->response, sizeof(workspace->response),
        "{\"entries\":[");
    for (size_t index = 0U; index < count && used < sizeof(workspace->response);
         ++index) {
        const terminal_log_entry_t *entry = &workspace->entries[index];
        json_escape_string(entry->text, workspace->escaped,
                           sizeof(workspace->escaped));
        const int written = snprintf(
            workspace->response + used, sizeof(workspace->response) - used,
            "%s{\"sequence\":%lu,\"time_ms\":%lu,\"level\":\"%c\",\"text\":\"%s\"}",
            index == 0U ? "" : ",",
            (unsigned long)entry->sequence,
            (unsigned long)entry->timestamp_ms,
            entry->level, workspace->escaped);
        if (written < 0 || (size_t)written >= sizeof(workspace->response) - used) {
            heap_caps_free(workspace);
            return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                       "Log response exceeded its buffer.");
        }
        used += (size_t)written;
    }

    const int ending = snprintf(
        workspace->response + used, sizeof(workspace->response) - used,
        "],\"latest\":%lu,\"boot_id\":%lu,\"dropped\":%s}",
        (unsigned long)latest_sequence,
        (unsigned long)terminal_log_boot_id(),
        dropped ? "true" : "false");
    if (ending < 0 || (size_t)ending >= sizeof(workspace->response) - used) {
        heap_caps_free(workspace);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Log response exceeded its buffer.");
    }

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    const esp_err_t send_error = httpd_resp_sendstr(request, workspace->response);
    heap_caps_free(workspace);
    return send_error;
}

static esp_err_t terminal_command_post_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }
    if (request->content_len < 1 ||
        request->content_len >= TERMINAL_COMMAND_WEB_MAX_LENGTH) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "Command length is invalid.");
    }

    char command[TERMINAL_COMMAND_WEB_MAX_LENGTH] = {0};
    size_t received_total = 0U;
    const size_t expected = (size_t)request->content_len;
    while (received_total < expected) {
        const int received = httpd_req_recv(
            request, command + received_total, expected - received_total);
        if (received <= 0) {
            return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                       "Command body could not be read.");
        }
        received_total += (size_t)received;
    }
    command[received_total] = '\0';

    uint32_t request_id = 0U;
    const esp_err_t submit_error =
        terminal_command_submit_web(command, &request_id);
    if (submit_error == ESP_ERR_INVALID_STATE) {
        httpd_resp_set_status(request, "409 Conflict");
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_sendstr(
            request, "{\"ok\":false,\"error\":\"command_busy\"}");
    }
    if (submit_error == ESP_ERR_NOT_SUPPORTED) {
        return terminal_service_unavailable(
            request, "Browser command worker is not enabled.");
    }
    if (submit_error != ESP_OK) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "Command is empty or contains unsupported characters.");
    }

    char response[64];
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":true,\"id\":%lu}",
                   (unsigned long)request_id);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, response);
}

static esp_err_t terminal_command_result_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    uint32_t request_id = 0U;
    if (!terminal_read_query_u32(request, "id", 0U, &request_id) ||
        request_id == 0U) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "A valid command ID is required.");
    }

    web_terminal_command_workspace_t *workspace =
        web_server_alloc_buffer(sizeof(*workspace));
    if (workspace == NULL) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Not enough memory for the command result.");
    }

    bool done = false;
    bool truncated = false;
    const esp_err_t read_error = terminal_command_get_web_result(
        request_id, workspace->output, sizeof(workspace->output),
        &done, &truncated);
    if (read_error != ESP_OK) {
        heap_caps_free(workspace);
        if (read_error == ESP_ERR_NOT_FOUND) {
            return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
                                       "Command result is no longer available.");
        }
        return terminal_service_unavailable(
            request, "Browser command worker is not available.");
    }

    json_escape_string(workspace->output, workspace->escaped,
                       sizeof(workspace->escaped));
    (void)snprintf(workspace->response, sizeof(workspace->response),
                   "{\"id\":%lu,\"done\":%s,\"truncated\":%s,\"output\":\"%s\"}",
                   (unsigned long)request_id,
                   done ? "true" : "false",
                   truncated ? "true" : "false",
                   workspace->escaped);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    const esp_err_t send_error = httpd_resp_sendstr(request, workspace->response);
    heap_caps_free(workspace);
    return send_error;
}

static esp_err_t clients_get_handler(httpd_req_t *request)
{
    track_http_client(request);
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    typedef struct {
        web_server_client_t clients[WEB_SERVER_CLIENT_LIMIT];
        char response[3200];
    } web_server_clients_workspace_t;

    web_server_clients_workspace_t *workspace =
        web_server_alloc_buffer(sizeof(*workspace));
    if (workspace == NULL) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Not enough memory for the client list.");
    }

    size_t count = 0U;
    if (web_server_get_clients(workspace->clients, WEB_SERVER_CLIENT_LIMIT,
                               &count) != ESP_OK) {
        heap_caps_free(workspace);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not read client list.");
    }

    char *response = workspace->response;
    const size_t response_size = sizeof(workspace->response);
    const char quote = '"';
    size_t used = (size_t)snprintf(response, response_size,
        "{%ccount%c:%u,%cclients%c:[", quote, quote, (unsigned)count,
        quote, quote);
    for (size_t i = 0; i < count && used < response_size; ++i) {
        const web_server_client_t *client = &workspace->clients[i];
        const int written = snprintf(
            response + used, response_size - used,
            "%s{%cip%c:%c%s%c,%cbrowser%c:%c%s%c,%cusername%c:%c%s%c,"
            "%crole%c:%c%s%c,%cauthenticated%c:%s,%cadministrator%c:%s,"
            "%cactive%c:%s,%crequests%c:%lu,%clast_seen_seconds%c:%lu,"
            "%csession_id%c:%lu,%cvisitor_id%c:%lu,%ccurrent_session%c:%s}",
            i == 0U ? "" : ",",
            quote, quote, quote, client->ip_address, quote,
            quote, quote, quote, client->browser, quote,
            quote, quote, quote, client->username, quote,
            quote, quote, quote, client->role, quote,
            quote, quote, client->authenticated ? "true" : "false",
            quote, quote, client->administrator ? "true" : "false",
            quote, quote, client->active ? "true" : "false",
            quote, quote, (unsigned long)client->request_count,
            quote, quote, (unsigned long)client->last_seen_seconds,
            quote, quote, (unsigned long)client->session_id,
            quote, quote, (unsigned long)client->visitor_id,
            quote, quote,
                (client->session_id != 0U &&
                 client->session_id == web_auth_peek_session_id(request))
                    ? "true" : "false");
        if (written < 0 || (size_t)written >= response_size - used) break;
        used += (size_t)written;
    }
    if (used + 3U >= response_size) {
        heap_caps_free(workspace);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Client list response exceeded its buffer.");
    }
    memcpy(response + used, "]}", 3U);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    const esp_err_t send_error = httpd_resp_sendstr(request, response);
    heap_caps_free(workspace);
    return send_error;
}

static esp_err_t ui_icon_test_config_get_handler(httpd_req_t *request)
{
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
#if SIBOS_CFG_WEB_SERVER_ICON_GLYPH_TEST_MODE
    return httpd_resp_sendstr(request, "{\"icon_glyph_test\":true}");
#else
    return httpd_resp_sendstr(request, "{\"icon_glyph_test\":false}");
#endif
}

static esp_err_t http_server_start(void)
{
    if (s_http_server != NULL) {
        return ESP_OK;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = SIBOS_CFG_WEB_SERVER_PORT;
    config.stack_size = SIBOS_CFG_WEB_SERVER_HTTPD_STACK_SIZE;
    config.task_priority = 2U;
    /*
     * Keep headroom for the authenticated account, storage, terminal, weather,
     * and OTA routes, plus future API additions. Remembered Sessions and the
     * flash-file routes already expanded the server beyond its original count.
     */
    config.max_uri_handlers = 64U;
    config.lru_purge_enable = true;
    /* Keep HTTP request handling on Core 0 and below LVGL's swdraw priority. */
    config.core_id = 0;
    /*
     * HTTP handlers access NVS and other flash-backed services. Keep this
     * task's stack in internal SRAM so it remains accessible if flash cache
     * is temporarily disabled by an NVS/flash operation.
     */
    config.task_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG,
             "HTTP server task: core=%d priority=%u stack=%u bytes (internal SRAM)",
             (int)config.core_id, (unsigned)config.task_priority,
             (unsigned)config.stack_size);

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
    static const httpd_uri_t favicon_uri = {
        .uri = "/favicon.png",
        .method = HTTP_GET,
        .handler = favicon_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t fontawesome_solid_uri = {
        .uri = "/webfonts/fa-solid-900-v2.woff2",
        .method = HTTP_GET,
        .handler = fontawesome_solid_get_handler,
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
    static const httpd_uri_t auth_users_uri = {
        .uri = "/api/auth/users",
        .method = HTTP_GET,
        .handler = auth_users_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t auth_user_create_uri = {
        .uri = "/api/auth/users/create",
        .method = HTTP_POST,
        .handler = auth_user_create_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t auth_user_delete_uri = {
        .uri = "/api/auth/users/delete",
        .method = HTTP_POST,
        .handler = auth_user_delete_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t auth_user_password_uri = {
        .uri = "/api/auth/users/password",
        .method = HTTP_POST,
        .handler = auth_user_password_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t auth_user_role_uri = {
        .uri = "/api/auth/users/role",
        .method = HTTP_POST,
        .handler = auth_user_role_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t auth_admin_credentials_uri = {
        .uri = "/api/auth/admin/credentials",
        .method = HTTP_POST,
        .handler = auth_admin_credentials_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t auth_nvs_pin_uri = {
        .uri = "/api/auth/nvs-pin",
        .method = HTTP_POST,
        .handler = auth_nvs_pin_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t status_uri = {
        .uri = "/api/status",
        .method = HTTP_GET,
        .handler = status_tracked_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t ui_icon_test_config_uri = {
        .uri = "/api/ui/icon-test",
        .method = HTTP_GET,
        .handler = ui_icon_test_config_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t telemetry_uri = {
        .uri = "/api/telemetry",
        .method = HTTP_GET,
        .handler = telemetry_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t telemetry_history_uri = {
        .uri = "/api/telemetry/history",
        .method = HTTP_GET,
        .handler = telemetry_history_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t files_uri = {
        .uri = "/api/files",
        .method = HTTP_GET,
        .handler = files_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t files_read_uri = {
        .uri = "/api/files/read",
        .method = HTTP_GET,
        .handler = files_read_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t files_download_uri = {
        .uri = "/api/files/download",
        .method = HTTP_GET,
        .handler = files_download_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t files_upload_uri = {
        .uri = "/api/files/upload",
        .method = HTTP_POST,
        .handler = files_upload_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t files_manage_uri = {
        .uri = "/api/files/manage",
        .method = HTTP_POST,
        .handler = files_manage_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t nvs_namespaces_uri = {
        .uri = "/api/nvs",
        .method = HTTP_GET,
        .handler = nvs_namespaces_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t nvs_keys_uri = {
        .uri = "/api/nvs/keys",
        .method = HTTP_GET,
        .handler = nvs_keys_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t nvs_value_uri = {
        .uri = "/api/nvs/value",
        .method = HTTP_GET,
        .handler = nvs_value_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t output_uri = {
        .uri = "/api/output",
        .method = HTTP_POST,
        .handler = output_post_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t remembered_sessions_uri = {
        .uri = "/api/auth/remembered",
        .method = HTTP_GET,
        .handler = web_auth_remembered_sessions_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t remembered_revoke_uri = {
        .uri = "/api/auth/remembered/revoke",
        .method = HTTP_POST,
        .handler = web_auth_remembered_revoke_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t remembered_revoke_account_uri = {
        .uri = "/api/auth/remembered/revoke-account",
        .method = HTTP_POST,
        .handler = web_auth_remembered_revoke_account_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t remembered_revoke_all_uri = {
        .uri = "/api/auth/remembered/revoke-all",
        .method = HTTP_POST,
        .handler = web_auth_remembered_revoke_all_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t clients_uri = {
        .uri = "/api/clients",
        .method = HTTP_GET,
        .handler = clients_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t visitor_nudge_status_uri = {
        .uri = "/api/visitor/nudge-status",
        .method = HTTP_GET,
        .handler = visitor_nudge_status_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t clients_nudge_uri = {
        .uri = "/api/clients/nudge",
        .method = HTTP_POST,
        .handler = clients_nudge_post_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t clients_revoke_uri = {
        .uri = "/api/clients/revoke",
        .method = HTTP_POST,
        .handler = clients_revoke_post_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t terminal_logs_uri = {
        .uri = "/api/terminal/logs",
        .method = HTTP_GET,
        .handler = terminal_logs_get_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t terminal_command_uri = {
        .uri = "/api/terminal/command",
        .method = HTTP_POST,
        .handler = terminal_command_post_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t terminal_command_result_uri = {
        .uri = "/api/terminal/command/result",
        .method = HTTP_GET,
        .handler = terminal_command_result_get_handler,
        .user_ctx = NULL,
    };

    error = httpd_register_uri_handler(server, &index_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &stylesheet_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &javascript_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &favicon_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &fontawesome_solid_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_status_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_setup_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_login_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_logout_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_users_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_user_create_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_user_delete_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_user_password_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_user_role_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_admin_credentials_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &auth_nvs_pin_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &remembered_sessions_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &remembered_revoke_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &remembered_revoke_account_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &remembered_revoke_all_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &status_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &ui_icon_test_config_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &telemetry_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &telemetry_history_uri);
#if defined(CONFIG_OPEN_METEO_WEATHER_ENABLE) && CONFIG_OPEN_METEO_WEATHER_ENABLE
    if (error == ESP_OK) error = web_weather_register(server);
#endif
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &files_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &files_read_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &files_download_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &files_upload_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &files_manage_uri);
    if (error == ESP_OK) error = web_flash_files_register(server);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &nvs_namespaces_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &nvs_keys_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &nvs_value_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &output_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &clients_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &visitor_nudge_status_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &clients_nudge_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &clients_revoke_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &terminal_logs_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &terminal_command_uri);
    if (error == ESP_OK) error = httpd_register_uri_handler(server, &terminal_command_result_uri);
    if (error == ESP_OK) error = web_ota_register_handlers(server);

    if (error != ESP_OK) {
        (void)httpd_stop(server);
        return error;
    }

    s_http_server = server;
    ESP_LOGI(TAG, "HTTP server listening on port %u",
             (unsigned)SIBOS_CFG_WEB_SERVER_PORT);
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
                         listener_ip, (unsigned)SIBOS_CFG_WEB_SERVER_PORT);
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

    esp_err_t error = web_auth_init();
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Authentication storage initialization failed: %s",
                 esp_err_to_name(error));
        status_set(WEB_SERVER_STATE_ERROR, error, NULL);
        return error;
    }

    ESP_LOGI(TAG, "Administrator account %s",
             web_auth_is_configured() ? "is configured" : "requires first-time setup");

    portENTER_CRITICAL(&s_status_lock);
    s_status.state = WEB_SERVER_STATE_WAITING_FOR_WIFI;
    s_status.last_error = ESP_OK;
    s_status.port = SIBOS_CFG_WEB_SERVER_PORT;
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
        status_set(WEB_SERVER_STATE_ERROR, error, NULL);
        return error;
    }

    error = esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_notify_handler, NULL,
        &s_wifi_event_instance);
    if (error != ESP_OK) {
        vTaskDelete(s_service_task);
        s_service_task = NULL;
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
