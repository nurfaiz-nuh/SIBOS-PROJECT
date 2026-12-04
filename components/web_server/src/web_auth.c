#include "web_auth.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "psa/crypto.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define WEB_AUTH_NVS_NAMESPACE       "yotta_auth"
#define WEB_AUTH_CREDENTIAL_KEY     "credential"
#define WEB_AUTH_USERNAME_KEY       "username"
#define WEB_AUTH_SALT_SIZE           16U
#define WEB_AUTH_HASH_SIZE           32U
#define WEB_AUTH_PASSWORD_MIN        12U
#define WEB_AUTH_PASSWORD_MAX        128U
#define WEB_AUTH_USERNAME_MAX        32U
#define WEB_AUTH_FORM_MAX           1024U
#define WEB_AUTH_ADMIN_SESSION_INDEX 0U
#define WEB_AUTH_ADMIN_SESSION_COUNT 2U
#define WEB_AUTH_MEMBER_SESSION_INDEX \
    (WEB_AUTH_ADMIN_SESSION_INDEX + WEB_AUTH_ADMIN_SESSION_COUNT)
#define WEB_AUTH_SESSION_COUNT       9U
#define WEB_AUTH_USER_LIMIT           8U
#define WEB_AUTH_USER_STORE_VERSION   1U
#define WEB_AUTH_USER_STORE_KEY       "users"
#define WEB_AUTH_SESSION_TOKEN_SIZE  32U
#define WEB_AUTH_SESSION_TTL_US      (8LL * 60LL * 60LL * 1000000LL)
#define WEB_AUTH_KDF_ITERATIONS      60000U
#define WEB_AUTH_LOGIN_MAX_FAILURES       5U
#define WEB_AUTH_LOGIN_WINDOW_US          (10LL * 60LL * 1000000LL)
#define WEB_AUTH_LOGIN_MIN_INTERVAL_US    (1LL * 1000000LL)
#define WEB_AUTH_LOGIN_BASE_LOCKOUT_US    (30LL * 1000000LL)
#define WEB_AUTH_LOGIN_MAX_LOCKOUT_LEVEL  4U
#define WEB_AUTH_LOGIN_RATE_LIMIT_SLOTS   16U
#define WEB_AUTH_LOGIN_IP_LEN             46U
#define WEB_AUTH_LOCAL_LOCKOUT_US         (30LL * 1000000LL)
#define WEB_AUTH_LOGIN_EVENT_QUEUE_LEN    4U

typedef struct {
    uint8_t salt[WEB_AUTH_SALT_SIZE];
    uint8_t hash[WEB_AUTH_HASH_SIZE];
    uint32_t iterations;
} web_auth_credential_t;

typedef struct {
    bool active;
    uint8_t token[WEB_AUTH_SESSION_TOKEN_SIZE];
    char username[WEB_AUTH_USERNAME_MAX + 1U];
    bool is_admin;
    uint32_t session_id;
    int64_t expires_at_us;
} web_auth_session_t;

typedef struct {
    char username[WEB_AUTH_USERNAME_MAX + 1U];
    uint8_t salt[WEB_AUTH_SALT_SIZE];
    uint8_t hash[WEB_AUTH_HASH_SIZE];
    uint32_t iterations;
} web_auth_user_record_t;

typedef struct {
    bool active;
    char ip_address[WEB_AUTH_LOGIN_IP_LEN];
    uint32_t failed_attempts;
    uint32_t penalty_level;
    int64_t failure_window_started_us;
    int64_t last_attempt_us;
    int64_t lockout_until_us;
    int64_t last_seen_us;
} web_auth_login_rate_record_t;

typedef enum {
    WEB_AUTH_LOGIN_RATE_ALLOWED = 0,
    WEB_AUTH_LOGIN_RATE_TOO_FAST,
    WEB_AUTH_LOGIN_RATE_LOCKED,
} web_auth_login_rate_result_t;

typedef struct {
    uint32_t version;
    uint32_t count;
    web_auth_user_record_t users[WEB_AUTH_USER_LIMIT];
} web_auth_user_store_t;

static web_auth_credential_t s_credential;
static char s_username[WEB_AUTH_USERNAME_MAX + 1U];
static web_auth_session_t s_sessions[WEB_AUTH_SESSION_COUNT];
static web_auth_user_store_t s_user_store;
/* ESP-IDF retains response-header value pointers until the response is sent. */
static char s_session_cookie_header[160];
static bool s_initialized;
static bool s_configured;
static web_auth_login_rate_record_t
    s_login_rate_limits[WEB_AUTH_LOGIN_RATE_LIMIT_SLOTS];
static portMUX_TYPE s_login_rate_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_local_unlock_failed_logins;
static int64_t s_local_unlock_lockout_until_us;
static char s_login_retry_after_header[16];
static QueueHandle_t s_login_event_queue;
static uint32_t s_next_session_id = 1U;

static esp_err_t send_json(httpd_req_t *request, const char *json);

static void queue_login_event(const char *username,
                              bool administrator,
                              web_auth_login_event_state_t state)
{
    if (username == NULL || username[0] == '\0' ||
        s_login_event_queue == NULL) {
        return;
    }

    web_auth_login_event_t event = {0};
    (void)strlcpy(event.username, username, sizeof(event.username));
    event.administrator = administrator;
    event.state = state;

    /* Keep the newest activity visible when several requests arrive together. */
    if (xQueueSend(s_login_event_queue, &event, 0) != pdTRUE) {
        web_auth_login_event_t discarded;
        (void)xQueueReceive(s_login_event_queue, &discarded, 0);
        (void)xQueueSend(s_login_event_queue, &event, 0);
    }
}

bool web_auth_take_login_event(web_auth_login_event_t *event)
{
    if (event == NULL || s_login_event_queue == NULL) {
        return false;
    }
    return xQueueReceive(s_login_event_queue, event, 0) == pdTRUE;
}

/*
 * PBKDF2-HMAC-SHA256, expressed as individual MAC operations so the HTTP
 * server task can yield between bounded batches. The PSA one-shot PBKDF2
 * derivation monopolizes the calling core for the entire 60k-round loop,
 * starving IDLE0 and triggering the task watchdog on this ESP32-S3 build.
 */
#define WEB_AUTH_KDF_YIELD_INTERVAL 256U

static bool password_hash(const char *password,
                          const uint8_t salt[WEB_AUTH_SALT_SIZE],
                          uint32_t iterations,
                          uint8_t output[WEB_AUTH_HASH_SIZE])
{
    if (password == NULL || salt == NULL || output == NULL ||
        iterations == 0U) {
        return false;
    }

    const size_t password_length = strlen(password);
    if (password_length == 0U) {
        return false;
    }

    const int64_t hash_started_us = esp_timer_get_time();
    int64_t batch_started_us = hash_started_us;
    uint64_t active_work_us = 0U;
    uint64_t max_batch_us = 0U;
    uint32_t yield_count = 0U;

    psa_status_t status = psa_crypto_init();
    if (status != PSA_SUCCESS) {
        return false;
    }

    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
    psa_set_key_bits(&attributes, password_length * 8U);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&attributes, PSA_ALG_HMAC(PSA_ALG_SHA_256));

    mbedtls_svc_key_id_t password_key = 0;
    status = psa_import_key(&attributes, (const uint8_t *)password,
                            password_length, &password_key);
    psa_reset_key_attributes(&attributes);
    if (status != PSA_SUCCESS) {
        return false;
    }

    uint8_t salt_block[WEB_AUTH_SALT_SIZE + 4U] = {0};
    uint8_t u[WEB_AUTH_HASH_SIZE] = {0};
    uint8_t next_u[WEB_AUTH_HASH_SIZE] = {0};
    size_t mac_length = 0U;

    memcpy(salt_block, salt, WEB_AUTH_SALT_SIZE);
    /* PBKDF2 block index 1, encoded as a 32-bit big-endian integer. */
    salt_block[WEB_AUTH_SALT_SIZE + 3U] = 1U;

    status = psa_mac_compute(password_key, PSA_ALG_HMAC(PSA_ALG_SHA_256),
                             salt_block, sizeof(salt_block),
                             u, sizeof(u), &mac_length);
    if (status == PSA_SUCCESS && mac_length == WEB_AUTH_HASH_SIZE) {
        memcpy(output, u, sizeof(u));
    } else if (status == PSA_SUCCESS) {
        status = PSA_ERROR_GENERIC_ERROR;
    }

    for (uint32_t iteration = 1U;
         status == PSA_SUCCESS && iteration < iterations;
         ++iteration) {
        mac_length = 0U;
        status = psa_mac_compute(password_key, PSA_ALG_HMAC(PSA_ALG_SHA_256),
                                 u, sizeof(u), next_u, sizeof(next_u),
                                 &mac_length);
        if (status != PSA_SUCCESS || mac_length != WEB_AUTH_HASH_SIZE) {
            if (status == PSA_SUCCESS) {
                status = PSA_ERROR_GENERIC_ERROR;
            }
            break;
        }

        memcpy(u, next_u, sizeof(u));
        for (size_t index = 0; index < WEB_AUTH_HASH_SIZE; ++index) {
            output[index] ^= u[index];
        }

        if ((iteration % WEB_AUTH_KDF_YIELD_INTERVAL) == 0U) {
            const int64_t batch_elapsed_us = esp_timer_get_time() - batch_started_us;
            if (batch_elapsed_us > 0) {
                active_work_us += (uint64_t)batch_elapsed_us;
                if ((uint64_t)batch_elapsed_us > max_batch_us) {
                    max_batch_us = (uint64_t)batch_elapsed_us;
                }
            }
            yield_count++;
            /* One RTOS tick lets IDLE0 and other ready tasks run. */
            vTaskDelay(1);
            batch_started_us = esp_timer_get_time();
        }
    }

    const int64_t final_batch_us = esp_timer_get_time() - batch_started_us;
    if (final_batch_us > 0) {
        active_work_us += (uint64_t)final_batch_us;
        if ((uint64_t)final_batch_us > max_batch_us) {
            max_batch_us = (uint64_t)final_batch_us;
        }
    }

    (void)psa_destroy_key(password_key);
    memset(salt_block, 0, sizeof(salt_block));
    memset(u, 0, sizeof(u));
    memset(next_u, 0, sizeof(next_u));
    const int64_t elapsed_us = esp_timer_get_time() - hash_started_us;
    ESP_LOGI("web_auth",
             "PBKDF2 timing: iterations=%lu wall=%lld ms active=%llu ms "
             "max_batch=%llu ms yields=%lu tick=%u ms core=%d priority=%u",
             (unsigned long)iterations,
             (long long)(elapsed_us / 1000LL),
             (unsigned long long)(active_work_us / 1000ULL),
             (unsigned long long)(max_batch_us / 1000ULL),
             (unsigned long)yield_count,
             (unsigned)portTICK_PERIOD_MS,
             xPortGetCoreID(),
             (unsigned)uxTaskPriorityGet(NULL));
    if (status != PSA_SUCCESS) {
        memset(output, 0, WEB_AUTH_HASH_SIZE);
        return false;
    }
    return true;
}

static void set_session_cookie(httpd_req_t *request,
                               const uint8_t token[WEB_AUTH_SESSION_TOKEN_SIZE]);

static bool constant_time_equal(const uint8_t *left,
                                const uint8_t *right,
                                size_t length)
{
    uint8_t difference = 0;
    for (size_t index = 0; index < length; ++index) {
        difference |= left[index] ^ right[index];
    }
    return difference == 0;
}

static bool username_is_valid(const char *username)
{
    if (username == NULL) {
        return false;
    }
    /* Bound the scan because persisted user records are fixed-size fields. */
    const size_t length = strnlen(username, WEB_AUTH_USERNAME_MAX + 1U);
    if (length < 3U || length > WEB_AUTH_USERNAME_MAX) {
        return false;
    }
    for (size_t index = 0; index < length; ++index) {
        const unsigned char value = (unsigned char)username[index];
        if (!(isalnum(value) || value == '_' || value == '-' || value == '.')) {
            return false;
        }
    }
    return true;
}

static bool password_is_valid(const char *password)
{
    if (password == NULL) {
        return false;
    }
    const size_t length = strlen(password);
    return length >= WEB_AUTH_PASSWORD_MIN &&
           length <= WEB_AUTH_PASSWORD_MAX;
}

static bool user_store_is_valid(void)
{
    if (s_user_store.version != WEB_AUTH_USER_STORE_VERSION ||
        s_user_store.count > WEB_AUTH_USER_LIMIT) {
        return false;
    }
    for (uint32_t index = 0U; index < s_user_store.count; ++index) {
        const web_auth_user_record_t *user = &s_user_store.users[index];
        if (!username_is_valid(user->username) ||
            user->iterations < 10000U || user->iterations > 1000000U ||
            (s_configured && strcasecmp(user->username, s_username) == 0)) {
            return false;
        }
        for (uint32_t other = index + 1U; other < s_user_store.count; ++other) {
            if (strcasecmp(user->username,
                           s_user_store.users[other].username) == 0) {
                return false;
            }
        }
    }
    return true;
}

esp_err_t web_auth_init(void)
{
    if (s_login_event_queue == NULL) {
        s_login_event_queue = xQueueCreate(WEB_AUTH_LOGIN_EVENT_QUEUE_LEN,
                                           sizeof(web_auth_login_event_t));
        if (s_login_event_queue == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    if (s_initialized) {
        return ESP_OK;
    }

    memset(&s_user_store, 0, sizeof(s_user_store));
    s_user_store.version = WEB_AUTH_USER_STORE_VERSION;

    nvs_handle_t handle;
    esp_err_t error = nvs_open(WEB_AUTH_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        s_configured = false;
        s_initialized = true;
        return ESP_OK;
    }
    if (error != ESP_OK) {
        return error;
    }

    size_t credential_size = sizeof(s_credential);
    error = nvs_get_blob(handle, WEB_AUTH_CREDENTIAL_KEY,
                         &s_credential, &credential_size);
    if (error == ESP_OK && credential_size == sizeof(s_credential)) {
        size_t username_size = sizeof(s_username);
        error = nvs_get_str(handle, WEB_AUTH_USERNAME_KEY,
                            s_username, &username_size);
        if (error == ESP_OK && username_is_valid(s_username) &&
            s_credential.iterations >= 10000U &&
            s_credential.iterations <= 1000000U) {
            s_configured = true;
        } else if (error == ESP_OK) {
            error = ESP_ERR_INVALID_STATE;
        }
    } else if (error == ESP_ERR_NVS_NOT_FOUND) {
        s_configured = false;
        error = ESP_OK;
    } else if (error == ESP_OK) {
        error = ESP_ERR_INVALID_SIZE;
    }

    if (error == ESP_OK) {
        size_t store_size = sizeof(s_user_store);
        const esp_err_t store_error = nvs_get_blob(
            handle, WEB_AUTH_USER_STORE_KEY, &s_user_store, &store_size);
        if (store_error == ESP_ERR_NVS_NOT_FOUND) {
            memset(&s_user_store, 0, sizeof(s_user_store));
            s_user_store.version = WEB_AUTH_USER_STORE_VERSION;
        } else if (store_error != ESP_OK) {
            error = store_error;
        } else if (store_size != sizeof(s_user_store) ||
                   !user_store_is_valid()) {
            error = ESP_ERR_INVALID_STATE;
        }
    }
    nvs_close(handle);

    if (error == ESP_OK) {
        s_initialized = true;
    } else {
        memset(&s_credential, 0, sizeof(s_credential));
        memset(s_username, 0, sizeof(s_username));
        memset(&s_user_store, 0, sizeof(s_user_store));
        s_configured = false;
    }
    return error;
}

bool web_auth_is_configured(void)
{
    if (!s_initialized && web_auth_init() != ESP_OK) {
        return false;
    }
    return s_configured;
}

static bool web_auth_request_ip_address(httpd_req_t *request,
                                        char ip_address[WEB_AUTH_LOGIN_IP_LEN])
{
    if (request == NULL || ip_address == NULL) return false;

    const int socket_fd = httpd_req_to_sockfd(request);
    if (socket_fd < 0) return false;

    struct sockaddr_storage peer = {0};
    socklen_t peer_length = sizeof(peer);
    if (getpeername(socket_fd, (struct sockaddr *)&peer, &peer_length) != 0) {
        return false;
    }

    const void *address = NULL;
    int address_family = peer.ss_family;
    if (peer.ss_family == AF_INET) {
        address = &((const struct sockaddr_in *)&peer)->sin_addr;
#if LWIP_IPV6
    } else if (peer.ss_family == AF_INET6) {
        const struct sockaddr_in6 *peer6 = (const struct sockaddr_in6 *)&peer;
        if (IN6_IS_ADDR_V4MAPPED(&peer6->sin6_addr)) {
            address_family = AF_INET;
            address = &peer6->sin6_addr.s6_addr[12];
        } else {
            address = &peer6->sin6_addr;
        }
#endif
    } else {
        return false;
    }

    return inet_ntop(address_family, address, ip_address,
                     WEB_AUTH_LOGIN_IP_LEN) != NULL && ip_address[0] != '\0';
}

/* Called with s_login_rate_lock held. The table is bounded and evicts the
 * least-recently-seen source record, never imposing a device-wide lockout. */
static web_auth_login_rate_record_t *login_rate_record_locked(
    const char *ip_address, int64_t now_us)
{
    web_auth_login_rate_record_t *slot = NULL;
    web_auth_login_rate_record_t *free_slot = NULL;
    web_auth_login_rate_record_t *oldest_slot = NULL;

    for (size_t index = 0U; index < WEB_AUTH_LOGIN_RATE_LIMIT_SLOTS; ++index) {
        web_auth_login_rate_record_t *record = &s_login_rate_limits[index];
        if (record->active && strcmp(record->ip_address, ip_address) == 0) {
            slot = record;
            break;
        }
        if (!record->active) {
            if (free_slot == NULL) free_slot = record;
        } else if (oldest_slot == NULL ||
                   record->last_seen_us < oldest_slot->last_seen_us) {
            oldest_slot = record;
        }
    }

    if (slot == NULL) {
        slot = free_slot != NULL ? free_slot : oldest_slot;
        if (slot == NULL) return NULL;
        memset(slot, 0, sizeof(*slot));
        slot->active = true;
        (void)strlcpy(slot->ip_address, ip_address,
                      sizeof(slot->ip_address));
    }

    if (slot->failure_window_started_us != 0 &&
        now_us - slot->failure_window_started_us > WEB_AUTH_LOGIN_WINDOW_US) {
        slot->failed_attempts = 0U;
        slot->penalty_level = 0U;
        slot->failure_window_started_us = 0;
        slot->lockout_until_us = 0;
    }
    if (slot->lockout_until_us <= now_us) {
        slot->lockout_until_us = 0;
    }
    slot->last_seen_us = now_us;
    return slot;
}

static web_auth_login_rate_result_t login_rate_check(
    const char *ip_address, int64_t now_us, uint32_t *retry_after_seconds)
{
    if (retry_after_seconds != NULL) *retry_after_seconds = 1U;

    portENTER_CRITICAL(&s_login_rate_lock);
    web_auth_login_rate_record_t *record =
        login_rate_record_locked(ip_address, now_us);
    if (record == NULL) {
        portEXIT_CRITICAL(&s_login_rate_lock);
        return WEB_AUTH_LOGIN_RATE_LOCKED;
    }

    web_auth_login_rate_result_t result = WEB_AUTH_LOGIN_RATE_ALLOWED;
    if (record->lockout_until_us > now_us) {
        const int64_t remaining_us = record->lockout_until_us - now_us;
        if (retry_after_seconds != NULL) {
            *retry_after_seconds = (uint32_t)((remaining_us + 999999LL) /
                                               1000000LL);
        }
        result = WEB_AUTH_LOGIN_RATE_LOCKED;
    } else if (record->last_attempt_us != 0 &&
               now_us - record->last_attempt_us <
                   WEB_AUTH_LOGIN_MIN_INTERVAL_US) {
        const int64_t remaining_us = WEB_AUTH_LOGIN_MIN_INTERVAL_US -
                                     (now_us - record->last_attempt_us);
        if (retry_after_seconds != NULL) {
            *retry_after_seconds = (uint32_t)((remaining_us + 999999LL) /
                                               1000000LL);
        }
        result = WEB_AUTH_LOGIN_RATE_TOO_FAST;
    } else {
        record->last_attempt_us = now_us;
    }
    portEXIT_CRITICAL(&s_login_rate_lock);
    return result;
}

static void login_rate_record_failure(const char *ip_address, int64_t now_us,
                                      uint32_t *lockout_seconds)
{
    if (lockout_seconds != NULL) *lockout_seconds = 0U;
    portENTER_CRITICAL(&s_login_rate_lock);
    web_auth_login_rate_record_t *record =
        login_rate_record_locked(ip_address, now_us);
    if (record != NULL) {
        if (record->failure_window_started_us == 0) {
            record->failure_window_started_us = now_us;
        }
        record->failed_attempts++;
        if (record->failed_attempts >= WEB_AUTH_LOGIN_MAX_FAILURES) {
            if (record->penalty_level < WEB_AUTH_LOGIN_MAX_LOCKOUT_LEVEL) {
                record->penalty_level++;
            }
            const int64_t cooldown_us = WEB_AUTH_LOGIN_BASE_LOCKOUT_US
                << (record->penalty_level - 1U);
            record->lockout_until_us = now_us + cooldown_us;
            record->failed_attempts = 0U;
            record->failure_window_started_us = now_us;
            if (lockout_seconds != NULL) {
                *lockout_seconds = (uint32_t)((cooldown_us + 999999LL) /
                                               1000000LL);
            }
        }
    }
    portEXIT_CRITICAL(&s_login_rate_lock);
}

static void login_rate_record_success(const char *ip_address, int64_t now_us)
{
    portENTER_CRITICAL(&s_login_rate_lock);
    web_auth_login_rate_record_t *record =
        login_rate_record_locked(ip_address, now_us);
    if (record != NULL) {
        record->failed_attempts = 0U;
        record->penalty_level = 0U;
        record->failure_window_started_us = 0;
        record->lockout_until_us = 0;
    }
    portEXIT_CRITICAL(&s_login_rate_lock);
}

static esp_err_t send_login_rate_limit_response(httpd_req_t *request,
                                                const char *error,
                                                uint32_t retry_after_seconds)
{
    (void)snprintf(s_login_retry_after_header,
                   sizeof(s_login_retry_after_header), "%lu",
                   (unsigned long)(retry_after_seconds > 0U
                       ? retry_after_seconds : 1U));
    httpd_resp_set_status(request, "429 Too Many Requests");
    (void)httpd_resp_set_hdr(request, "Retry-After",
                             s_login_retry_after_header);
    char response[96];
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":false,\"error\":\"%s\"}", error);
    return send_json(request, response);
}

bool web_auth_verify_admin_password(const char *password)
{
    if (!s_initialized && web_auth_init() != ESP_OK) {
        return false;
    }
    if (!s_configured || !password_is_valid(password)) {
        return false;
    }

    const int64_t now = esp_timer_get_time();
    if (now < s_local_unlock_lockout_until_us) {
        return false;
    }

    uint8_t calculated_hash[WEB_AUTH_HASH_SIZE] = {0};
    const bool hash_ok = password_hash(
        password, s_credential.salt, s_credential.iterations,
        calculated_hash);
    const bool valid = hash_ok &&
        constant_time_equal(calculated_hash, s_credential.hash,
                            sizeof(calculated_hash));
    memset(calculated_hash, 0, sizeof(calculated_hash));

    if (valid) {
        s_local_unlock_failed_logins = 0U;
        s_local_unlock_lockout_until_us = 0;
    } else {
        s_local_unlock_failed_logins++;
        if (s_local_unlock_failed_logins >= WEB_AUTH_LOGIN_MAX_FAILURES) {
            s_local_unlock_failed_logins = 0U;
            s_local_unlock_lockout_until_us = now + WEB_AUTH_LOCAL_LOCKOUT_US;
        }
    }
    return valid;
}

static int hex_value(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

static bool token_from_cookie(httpd_req_t *request,
                              uint8_t token[WEB_AUTH_SESSION_TOKEN_SIZE])
{
    const size_t header_length = httpd_req_get_hdr_value_len(request, "Cookie");
    if (header_length == 0U || header_length >= 256U) {
        return false;
    }

    char cookie[256];
    if (httpd_req_get_hdr_value_str(request, "Cookie",
                                    cookie, sizeof(cookie)) != ESP_OK) {
        return false;
    }

    const char *position = cookie;
    while ((position = strstr(position, "yotta_session=")) != NULL) {
        const char *boundary = position;
        while (boundary > cookie && boundary[-1] == ' ') {
            --boundary;
        }
        const bool at_cookie_start = boundary == cookie;
        const bool after_separator = !at_cookie_start && boundary[-1] == ';';
        if (at_cookie_start || after_separator) {
            position += sizeof("yotta_session=") - 1U;
            if (strlen(position) < WEB_AUTH_SESSION_TOKEN_SIZE * 2U) {
                return false;
            }
            for (size_t index = 0; index < WEB_AUTH_SESSION_TOKEN_SIZE; ++index) {
                const int high = hex_value(position[index * 2U]);
                const int low = hex_value(position[index * 2U + 1U]);
                if (high < 0 || low < 0) {
                    return false;
                }
                token[index] = (uint8_t)((high << 4) | low);
            }
            const char terminator = position[WEB_AUTH_SESSION_TOKEN_SIZE * 2U];
            return terminator == '\0' || terminator == ';' || terminator == ' ';
        }
        ++position;
    }
    return false;
}

static web_auth_session_t *find_session(httpd_req_t *request)
{
    uint8_t token[WEB_AUTH_SESSION_TOKEN_SIZE];
    if (!token_from_cookie(request, token)) {
        return NULL;
    }

    const int64_t now = esp_timer_get_time();
    for (size_t index = 0; index < WEB_AUTH_SESSION_COUNT; ++index) {
        web_auth_session_t *session = &s_sessions[index];
        if (!session->active) {
            continue;
        }
        if (session->expires_at_us <= now) {
            memset(session, 0, sizeof(*session));
            continue;
        }
        if (constant_time_equal(session->token, token, sizeof(token))) {
            session->expires_at_us = now + WEB_AUTH_SESSION_TTL_US;
            set_session_cookie(request, session->token);
            memset(token, 0, sizeof(token));
            return session;
        }
    }
    memset(token, 0, sizeof(token));
    return NULL;
}

bool web_auth_request_authenticated(httpd_req_t *request)
{
    return request != NULL && find_session(request) != NULL;
}

bool web_auth_request_is_admin(httpd_req_t *request)
{
    web_auth_session_t *session = request != NULL ? find_session(request) : NULL;
    return session != NULL && session->is_admin;
}

const char *web_auth_request_username(httpd_req_t *request)
{
    web_auth_session_t *session = request != NULL ? find_session(request) : NULL;
    return session != NULL ? session->username : "";
}

/*
 * Observe session identity without extending its expiry or adding response
 * headers. Client tracking uses this so it cannot interfere with the handler's
 * normal authentication check or response-cookie renewal.
 */
const char *web_auth_peek_username(httpd_req_t *request)
{
    uint8_t token[WEB_AUTH_SESSION_TOKEN_SIZE] = {0};
    if (request == NULL || !token_from_cookie(request, token)) {
        memset(token, 0, sizeof(token));
        return "";
    }

    const int64_t now = esp_timer_get_time();
    for (size_t index = 0; index < WEB_AUTH_SESSION_COUNT; ++index) {
        const web_auth_session_t *session = &s_sessions[index];
        if (session->active && session->expires_at_us > now &&
            constant_time_equal(session->token, token, sizeof(token))) {
            memset(token, 0, sizeof(token));
            return session->username;
        }
    }

    memset(token, 0, sizeof(token));
    return "";
}

bool web_auth_peek_is_admin(httpd_req_t *request)
{
    uint8_t token[WEB_AUTH_SESSION_TOKEN_SIZE] = {0};
    if (request == NULL || !token_from_cookie(request, token)) {
        memset(token, 0, sizeof(token));
        return false;
    }

    const int64_t now = esp_timer_get_time();
    bool is_admin = false;
    for (size_t index = 0; index < WEB_AUTH_SESSION_COUNT; ++index) {
        const web_auth_session_t *session = &s_sessions[index];
        if (session->active && session->expires_at_us > now &&
            constant_time_equal(session->token, token, sizeof(token))) {
            is_admin = session->is_admin;
            break;
        }
    }
    memset(token, 0, sizeof(token));
    return is_admin;
}

uint32_t web_auth_peek_session_id(httpd_req_t *request)
{
    uint8_t token[WEB_AUTH_SESSION_TOKEN_SIZE] = {0};
    if (request == NULL || !token_from_cookie(request, token)) {
        memset(token, 0, sizeof(token));
        return 0U;
    }

    const int64_t now = esp_timer_get_time();
    uint32_t session_id = 0U;
    for (size_t index = 0U; index < WEB_AUTH_SESSION_COUNT; ++index) {
        const web_auth_session_t *session = &s_sessions[index];
        if (session->active && session->expires_at_us > now &&
            constant_time_equal(session->token, token, sizeof(token))) {
            session_id = session->session_id;
            break;
        }
    }
    memset(token, 0, sizeof(token));
    return session_id;
}

bool web_auth_session_is_active(uint32_t session_id)
{
    if (session_id == 0U) return false;
    const int64_t now = esp_timer_get_time();
    for (size_t index = 0U; index < WEB_AUTH_SESSION_COUNT; ++index) {
        if (s_sessions[index].active &&
            s_sessions[index].session_id == session_id &&
            s_sessions[index].expires_at_us > now) {
            return true;
        }
    }
    return false;
}

esp_err_t web_auth_revoke_session(uint32_t session_id)
{
    if (session_id == 0U) return ESP_ERR_INVALID_ARG;

    for (size_t index = 0U; index < WEB_AUTH_SESSION_COUNT; ++index) {
        if (s_sessions[index].active &&
            s_sessions[index].session_id == session_id) {
            memset(&s_sessions[index], 0, sizeof(s_sessions[index]));
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t web_auth_require_session(httpd_req_t *request)
{
    if (web_auth_request_authenticated(request)) {
        return ESP_OK;
    }

    httpd_resp_set_status(request, "401 Unauthorized");
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    (void)httpd_resp_sendstr(request,
                             "{\"ok\":false,\"error\":\"authentication_required\"}");
    /* A completed 401 response is not successful authorization. */
    return ESP_ERR_INVALID_STATE;
}

esp_err_t web_auth_require_admin_session(httpd_req_t *request)
{
    if (web_auth_request_is_admin(request)) {
        return ESP_OK;
    }
    if (!web_auth_request_authenticated(request)) {
        return web_auth_require_session(request);
    }
    httpd_resp_set_status(request, "403 Forbidden");
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    (void)httpd_resp_sendstr(request,
                             "{\"ok\":false,\"error\":\"administrator_required\"}");
    return ESP_ERR_INVALID_STATE;
}

bool web_auth_origin_is_same_site(httpd_req_t *request)
{
    char origin[160];
    char host[96];
    if (httpd_req_get_hdr_value_str(request, "Origin", origin,
                                    sizeof(origin)) != ESP_OK ||
        httpd_req_get_hdr_value_str(request, "Host", host,
                                    sizeof(host)) != ESP_OK) {
        return false;
    }

    static const char scheme[] = "http://";
    if (strncmp(origin, scheme, sizeof(scheme) - 1U) != 0) {
        return false;
    }
    const char *origin_host = origin + sizeof(scheme) - 1U;
    const char *path = strchr(origin_host, '/');
    const size_t origin_host_length = path != NULL
        ? (size_t)(path - origin_host) : strlen(origin_host);
    return origin_host_length == strlen(host) &&
           strncmp(origin_host, host, origin_host_length) == 0;
}

static esp_err_t read_form(httpd_req_t *request,
                           char username[WEB_AUTH_USERNAME_MAX + 1U],
                           char password[WEB_AUTH_PASSWORD_MAX + 1U])
{
    if (request->content_len <= 0 ||
        request->content_len >= (int)WEB_AUTH_FORM_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }

    char body[WEB_AUTH_FORM_MAX];
    size_t received_total = 0;
    while (received_total < (size_t)request->content_len) {
        const int received = httpd_req_recv(
            request, body + received_total,
            (size_t)request->content_len - received_total);
        if (received <= 0) {
            return ESP_FAIL;
        }
        received_total += (size_t)received;
    }
    body[received_total] = '\0';

    username[0] = '\0';
    password[0] = '\0';
    if (httpd_query_key_value(body, "username", username,
                              WEB_AUTH_USERNAME_MAX + 1U) != ESP_OK ||
        httpd_query_key_value(body, "password", password,
                              WEB_AUTH_PASSWORD_MAX + 1U) != ESP_OK) {
        memset(body, 0, sizeof(body));
        return ESP_ERR_INVALID_ARG;
    }
    memset(body, 0, sizeof(body));
    return ESP_OK;
}

static esp_err_t send_json(httpd_req_t *request, const char *json);

static esp_err_t read_management_form(httpd_req_t *request,
                                      char body[WEB_AUTH_FORM_MAX])
{
    if (request == NULL || body == NULL || request->content_len <= 0 ||
        request->content_len >= (int)WEB_AUTH_FORM_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }

    size_t received_total = 0U;
    while (received_total < (size_t)request->content_len) {
        const int received = httpd_req_recv(
            request, body + received_total,
            (size_t)request->content_len - received_total);
        if (received <= 0) {
            memset(body, 0, WEB_AUTH_FORM_MAX);
            return ESP_FAIL;
        }
        received_total += (size_t)received;
    }
    body[received_total] = '\0';
    return ESP_OK;
}

static esp_err_t read_management_field(const char *body,
                                       const char *field,
                                       char *value,
                                       size_t value_size,
                                       bool required)
{
    if (body == NULL || field == NULL || value == NULL || value_size == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    value[0] = '\0';
    const esp_err_t error = httpd_query_key_value(body, field,
                                                   value, value_size);
    if (!required && error == ESP_ERR_NOT_FOUND) {
        value[0] = '\0';
        return ESP_OK;
    }
    return error;
}

static esp_err_t send_management_error(httpd_req_t *request,
                                       const char *status,
                                       const char *error)
{
    char response[112];
    httpd_resp_set_status(request, status);
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":false,\"error\":\"%s\"}", error);
    return send_json(request, response);
}

static void set_session_cookie(httpd_req_t *request,
                               const uint8_t token[WEB_AUTH_SESSION_TOKEN_SIZE])
{
    static const char digits[] = "0123456789abcdef";
    /*
     * httpd_resp_set_hdr() stores this pointer rather than copying the value.
     * The HTTP server sends the response after this function returns, so a
     * stack-local cookie buffer would be invalid/corrupted by then. ESP-IDF
     * dispatches URI handlers serially on the HTTP server task, making this
     * persistent buffer safe for the current single-server design.
     */
    size_t offset = (size_t)snprintf(
        s_session_cookie_header, sizeof(s_session_cookie_header),
        "yotta_session=");
    for (size_t index = 0; index < WEB_AUTH_SESSION_TOKEN_SIZE; ++index) {
        s_session_cookie_header[offset++] = digits[token[index] >> 4];
        s_session_cookie_header[offset++] = digits[token[index] & 0x0fU];
    }
    (void)snprintf(s_session_cookie_header + offset,
                   sizeof(s_session_cookie_header) - offset,
                   "; Path=/; Max-Age=28800; HttpOnly; SameSite=Strict");
    (void)httpd_resp_set_hdr(request, "Set-Cookie", s_session_cookie_header);
}

static void clear_session_cookie(httpd_req_t *request)
{
    (void)httpd_resp_set_hdr(
        request, "Set-Cookie",
        "yotta_session=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict");
}

static uint32_t allocate_session_id(void)
{
    for (size_t attempt = 0U; attempt < 16U; ++attempt) {
        const uint32_t candidate = esp_random();
        if (candidate == 0U) continue;

        bool in_use = false;
        for (size_t index = 0U; index < WEB_AUTH_SESSION_COUNT; ++index) {
            if (s_sessions[index].active &&
                s_sessions[index].session_id == candidate) {
                in_use = true;
                break;
            }
        }
        if (!in_use) return candidate;
    }

    /* Random collisions are extraordinarily unlikely; retain a deterministic
     * nonzero fallback so session creation still has a unique local handle. */
    for (;;) {
        uint32_t candidate = s_next_session_id++;
        if (candidate == 0U) candidate = s_next_session_id++;
        bool in_use = false;
        for (size_t index = 0U; index < WEB_AUTH_SESSION_COUNT; ++index) {
            if (s_sessions[index].active &&
                s_sessions[index].session_id == candidate) {
                in_use = true;
                break;
            }
        }
        if (!in_use) return candidate;
    }
}

static bool create_session(httpd_req_t *request,
                           const char *username, bool is_admin)
{
    const int64_t now = esp_timer_get_time();
    const size_t first = is_admin
        ? WEB_AUTH_ADMIN_SESSION_INDEX : WEB_AUTH_MEMBER_SESSION_INDEX;
    const size_t limit = is_admin
        ? (WEB_AUTH_ADMIN_SESSION_INDEX + WEB_AUTH_ADMIN_SESSION_COUNT)
        : WEB_AUTH_SESSION_COUNT;
    web_auth_session_t *slot = NULL;

    /* The first two slots are reserved for administrator sessions. Regular
     * users can use the remaining seven slots. Expired records are reclaimed
     * here, but active sessions are never silently replaced. */
    for (size_t index = first; index < limit; ++index) {
        if (s_sessions[index].active &&
            s_sessions[index].expires_at_us <= now) {
            memset(&s_sessions[index], 0, sizeof(s_sessions[index]));
        }
        if (!s_sessions[index].active && slot == NULL) {
            slot = &s_sessions[index];
        }
    }
    if (slot == NULL) {
        return false;
    }

    memset(slot, 0, sizeof(*slot));
    esp_fill_random(slot->token, sizeof(slot->token));
    slot->active = true;
    slot->session_id = allocate_session_id();
    slot->expires_at_us = now + WEB_AUTH_SESSION_TTL_US;
    (void)strlcpy(slot->username, username, sizeof(slot->username));
    slot->is_admin = is_admin;
    set_session_cookie(request, slot->token);
    return true;
}

static esp_err_t send_json(httpd_req_t *request, const char *json)
{
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    return httpd_resp_sendstr(request, json);
}

esp_err_t web_auth_status_handler(httpd_req_t *request)
{
    const char *username = web_auth_request_username(request);
    const bool authenticated = username[0] != '\0';
    const bool is_admin = authenticated && web_auth_peek_is_admin(request);
    char response[192];
    (void)snprintf(response, sizeof(response),
                   "{\"configured\":%s,\"authenticated\":%s,"
                   "\"username\":\"%s\",\"role\":\"%s\"}",
                   s_configured ? "true" : "false",
                   authenticated ? "true" : "false",
                   username, is_admin ? "admin" : "user");
    return send_json(request, response);
}

esp_err_t web_auth_setup_handler(httpd_req_t *request)
{
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }
    if (s_configured) {
        httpd_resp_set_status(request, "409 Conflict");
        return send_json(request, "{\"ok\":false,\"error\":\"already_configured\"}");
    }

    char username[WEB_AUTH_USERNAME_MAX + 1U];
    char password[WEB_AUTH_PASSWORD_MAX + 1U];
    const esp_err_t form_error = read_form(request, username, password);
    if (form_error != ESP_OK ||
        !username_is_valid(username) || !password_is_valid(password)) {
        memset(password, 0, sizeof(password));
        return httpd_resp_send_err(
            request, HTTPD_400_BAD_REQUEST,
            "Use a 3-32 character username and a password of 12-128 characters.");
    }

    web_auth_credential_t credential = {0};
    esp_fill_random(credential.salt, sizeof(credential.salt));
    credential.iterations = WEB_AUTH_KDF_ITERATIONS;
    if (!password_hash(password, credential.salt, credential.iterations,
                       credential.hash)) {
        memset(password, 0, sizeof(password));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Password hashing failed.");
    }
    memset(password, 0, sizeof(password));

    nvs_handle_t handle = 0;
    bool handle_open = false;
    esp_err_t error = nvs_open(WEB_AUTH_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (error == ESP_OK) {
        handle_open = true;
        error = nvs_set_blob(handle, WEB_AUTH_CREDENTIAL_KEY,
                             &credential, sizeof(credential));
    }
    if (error == ESP_OK) {
        error = nvs_set_str(handle, WEB_AUTH_USERNAME_KEY, username);
    }
    if (error == ESP_OK) {
        error = nvs_commit(handle);
    }
    if (handle_open) {
        nvs_close(handle);
    }
    if (error != ESP_OK) {
        memset(&credential, 0, sizeof(credential));
        memset(password, 0, sizeof(password));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not save administrator credentials.");
    }

    s_credential = credential;
    memset(&credential, 0, sizeof(credential));
    /* The persistent verifier was committed; only the username is needed in RAM. */
    (void)strlcpy(s_username, username, sizeof(s_username));
    s_configured = true;
    if (!create_session(request, s_username, true)) {
        return send_management_error(request, "409 Conflict",
                                     "session_limit_reached");
    }
    return send_json(request, "{\"ok\":true,\"role\":\"admin\"}");
}

esp_err_t web_auth_users_handler(httpd_req_t *request)
{
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    char response[768] = {0};
    size_t used = (size_t)snprintf(
        response, sizeof(response),
        "{\"ok\":true,\"count\":%u,\"users\":["
        "{\"username\":\"%s\",\"role\":\"administrator\"}",
        (unsigned)(s_user_store.count + 1U), s_username);
    for (uint32_t index = 0U;
         index < s_user_store.count && used < sizeof(response);
         ++index) {
        const web_auth_user_record_t *user = &s_user_store.users[index];
        const int written = snprintf(
            response + used, sizeof(response) - used,
            ",{\"username\":\"%s\",\"role\":\"user\"}",
            user->username);
        if (written < 0 || (size_t)written >= sizeof(response) - used) {
            return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                       "Account list response exceeded its buffer.");
        }
        used += (size_t)written;
    }
    if (used + 3U >= sizeof(response)) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Account list response exceeded its buffer.");
    }
    memcpy(response + used, "]}", 3U);
    return send_json(request, response);
}

esp_err_t web_auth_user_create_handler(httpd_req_t *request)
{
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    char username[WEB_AUTH_USERNAME_MAX + 1U] = {0};
    char password[WEB_AUTH_PASSWORD_MAX + 1U] = {0};
    const esp_err_t form_error = read_form(request, username, password);
    if (form_error != ESP_OK || !username_is_valid(username) ||
        !password_is_valid(password)) {
        memset(password, 0, sizeof(password));
        httpd_resp_set_status(request, "400 Bad Request");
        return send_json(request,
                         "{\"ok\":false,\"error\":\"invalid_account\"}");
    }

    if (strcasecmp(username, s_username) == 0) {
        memset(password, 0, sizeof(password));
        httpd_resp_set_status(request, "409 Conflict");
        return send_json(request,
                         "{\"ok\":false,\"error\":\"username_exists\"}");
    }
    for (uint32_t index = 0U; index < s_user_store.count; ++index) {
        if (strcasecmp(username, s_user_store.users[index].username) == 0) {
            memset(password, 0, sizeof(password));
            httpd_resp_set_status(request, "409 Conflict");
            return send_json(request,
                             "{\"ok\":false,\"error\":\"username_exists\"}");
        }
    }
    if (s_user_store.count >= WEB_AUTH_USER_LIMIT) {
        memset(password, 0, sizeof(password));
        httpd_resp_set_status(request, "409 Conflict");
        return send_json(request,
                         "{\"ok\":false,\"error\":\"account_limit_reached\"}");
    }

    web_auth_user_store_t next_store = s_user_store;
    web_auth_user_record_t *record = &next_store.users[next_store.count];
    memset(record, 0, sizeof(*record));
    (void)strlcpy(record->username, username, sizeof(record->username));
    esp_fill_random(record->salt, sizeof(record->salt));
    record->iterations = WEB_AUTH_KDF_ITERATIONS;
    const bool hash_ok = password_hash(password, record->salt,
                                       record->iterations, record->hash);
    memset(password, 0, sizeof(password));
    if (!hash_ok) {
        memset(&next_store, 0, sizeof(next_store));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Password hashing failed.");
    }
    next_store.count++;

    nvs_handle_t handle = 0;
    esp_err_t error = nvs_open(WEB_AUTH_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (error == ESP_OK) {
        error = nvs_set_blob(handle, WEB_AUTH_USER_STORE_KEY,
                             &next_store, sizeof(next_store));
        if (error == ESP_OK) error = nvs_commit(handle);
        nvs_close(handle);
    }
    if (error != ESP_OK) {
        memset(&next_store, 0, sizeof(next_store));
        ESP_LOGE("web_auth", "Could not persist a new user account: %s",
                 esp_err_to_name(error));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not save the new user account.");
    }

    s_user_store = next_store;
    memset(&next_store, 0, sizeof(next_store));
    return send_json(request, "{\"ok\":true}");
}

esp_err_t web_auth_delete_user(const char *username)
{
    if (username == NULL || !username_is_valid(username)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized && web_auth_init() != ESP_OK) {
        return ESP_ERR_INVALID_STATE;
    }
    if (strcasecmp(username, s_username) == 0) {
        /* The built-in administrator credential is managed through setup,
         * not the additional-user store. It must never be deleted here. */
        return ESP_ERR_INVALID_STATE;
    }

    uint32_t user_index = s_user_store.count;
    for (uint32_t index = 0U; index < s_user_store.count; ++index) {
        if (strcasecmp(username, s_user_store.users[index].username) == 0) {
            user_index = index;
            break;
        }
    }
    if (user_index >= s_user_store.count) return ESP_ERR_NOT_FOUND;

    web_auth_user_store_t next_store = s_user_store;
    const uint32_t remaining = next_store.count - user_index - 1U;
    if (remaining > 0U) {
        memmove(&next_store.users[user_index],
                &next_store.users[user_index + 1U],
                (size_t)remaining * sizeof(next_store.users[0]));
    }
    next_store.count--;
    memset(&next_store.users[next_store.count], 0,
           sizeof(next_store.users[next_store.count]));

    nvs_handle_t handle = 0;
    esp_err_t error = nvs_open(WEB_AUTH_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (error == ESP_OK) {
        error = nvs_set_blob(handle, WEB_AUTH_USER_STORE_KEY,
                             &next_store, sizeof(next_store));
        if (error == ESP_OK) error = nvs_commit(handle);
        nvs_close(handle);
    }
    if (error != ESP_OK) {
        memset(&next_store, 0, sizeof(next_store));
        ESP_LOGE("web_auth", "Could not persist user deletion: %s",
                 esp_err_to_name(error));
        return error;
    }

    s_user_store = next_store;
    memset(&next_store, 0, sizeof(next_store));

    /* Deleting an account also invalidates every session belonging to it. */
    for (size_t index = 0U; index < WEB_AUTH_SESSION_COUNT; ++index) {
        if (s_sessions[index].active &&
            strcasecmp(s_sessions[index].username, username) == 0) {
            memset(&s_sessions[index], 0, sizeof(s_sessions[index]));
        }
    }
    return ESP_OK;
}

esp_err_t web_auth_user_delete_handler(httpd_req_t *request)
{
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    char body[WEB_AUTH_FORM_MAX] = {0};
    char username[WEB_AUTH_USERNAME_MAX + 1U] = {0};
    char password[WEB_AUTH_PASSWORD_MAX + 1U] = {0};
    char confirmation[WEB_AUTH_PASSWORD_MAX + 1U] = {0};
    esp_err_t error = read_management_form(request, body);
    if (error == ESP_OK) {
        error = read_management_field(body, "username", username,
                                      sizeof(username), true);
    }
    memset(body, 0, sizeof(body));
    memset(password, 0, sizeof(password));
    memset(confirmation, 0, sizeof(confirmation));
    if (error != ESP_OK || !username_is_valid(username)) {
        memset(username, 0, sizeof(username));
        return send_management_error(request, "400 Bad Request",
                                     "invalid_username");
    }

    error = web_auth_delete_user(username);
    memset(username, 0, sizeof(username));
    if (error == ESP_OK) {
        return send_json(request, "{\"ok\":true}");
    }
    if (error == ESP_ERR_NOT_FOUND) {
        return send_management_error(request, "404 Not Found", "user_not_found");
    }
    if (error == ESP_ERR_INVALID_STATE) {
        return send_management_error(request, "409 Conflict", "administrator_protected");
    }
    ESP_LOGE("web_auth", "Could not delete account: %s", esp_err_to_name(error));
    return send_management_error(request, "500 Internal Server Error",
                                 "account_delete_failed");
}

esp_err_t web_auth_user_password_handler(httpd_req_t *request)
{
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    char body[WEB_AUTH_FORM_MAX] = {0};
    char username[WEB_AUTH_USERNAME_MAX + 1U] = {0};
    char password[WEB_AUTH_PASSWORD_MAX + 1U] = {0};
    char confirmation[WEB_AUTH_PASSWORD_MAX + 1U] = {0};
    esp_err_t error = read_management_form(request, body);
    if (error == ESP_OK) {
        error = read_management_field(body, "username", username,
                                      sizeof(username), true);
    }
    if (error == ESP_OK) {
        error = read_management_field(body, "password", password,
                                      sizeof(password), true);
    }
    if (error == ESP_OK) {
        error = read_management_field(body, "confirm", confirmation,
                                      sizeof(confirmation), true);
    }
    memset(body, 0, sizeof(body));
    if (error != ESP_OK || !username_is_valid(username) ||
        !password_is_valid(password)) {
        memset(username, 0, sizeof(username));
        memset(password, 0, sizeof(password));
        memset(confirmation, 0, sizeof(confirmation));
        return send_management_error(request, "400 Bad Request",
                                     "invalid_account");
    }
    if (strcmp(password, confirmation) != 0) {
        memset(username, 0, sizeof(username));
        memset(password, 0, sizeof(password));
        memset(confirmation, 0, sizeof(confirmation));
        return send_management_error(request, "400 Bad Request",
                                     "password_mismatch");
    }
    memset(confirmation, 0, sizeof(confirmation));

    if (strcasecmp(username, s_username) == 0) {
        memset(username, 0, sizeof(username));
        memset(password, 0, sizeof(password));
        return send_management_error(request, "409 Conflict",
                                     "administrator_protected");
    }

    uint32_t user_index = s_user_store.count;
    for (uint32_t index = 0U; index < s_user_store.count; ++index) {
        if (strcasecmp(username, s_user_store.users[index].username) == 0) {
            user_index = index;
            break;
        }
    }
    if (user_index >= s_user_store.count) {
        memset(username, 0, sizeof(username));
        memset(password, 0, sizeof(password));
        return send_management_error(request, "404 Not Found", "user_not_found");
    }

    web_auth_user_store_t next_store = s_user_store;
    web_auth_user_record_t *record = &next_store.users[user_index];
    esp_fill_random(record->salt, sizeof(record->salt));
    record->iterations = WEB_AUTH_KDF_ITERATIONS;
    const bool hash_ok = password_hash(password, record->salt,
                                       record->iterations, record->hash);
    memset(password, 0, sizeof(password));
    memset(username, 0, sizeof(username));
    if (!hash_ok) {
        memset(&next_store, 0, sizeof(next_store));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Password hashing failed.");
    }

    nvs_handle_t handle = 0;
    error = nvs_open(WEB_AUTH_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (error == ESP_OK) {
        error = nvs_set_blob(handle, WEB_AUTH_USER_STORE_KEY,
                             &next_store, sizeof(next_store));
        if (error == ESP_OK) error = nvs_commit(handle);
        nvs_close(handle);
    }
    if (error != ESP_OK) {
        memset(&next_store, 0, sizeof(next_store));
        ESP_LOGE("web_auth", "Could not persist a member password change: %s",
                 esp_err_to_name(error));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not save the new password.");
    }

    s_user_store = next_store;
    memset(&next_store, 0, sizeof(next_store));
    const char *changed_username = s_user_store.users[user_index].username;
    for (size_t index = 0U; index < WEB_AUTH_SESSION_COUNT; ++index) {
        if (s_sessions[index].active &&
            strcasecmp(s_sessions[index].username, changed_username) == 0) {
            memset(&s_sessions[index], 0, sizeof(s_sessions[index]));
        }
    }
    return send_json(request, "{\"ok\":true}");
}

esp_err_t web_auth_admin_credentials_handler(httpd_req_t *request)
{
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    const uint32_t current_session_id = web_auth_peek_session_id(request);
    if (current_session_id == 0U) {
        return send_management_error(request, "401 Unauthorized",
                                     "authentication_required");
    }

    char body[WEB_AUTH_FORM_MAX] = {0};
    char username[WEB_AUTH_USERNAME_MAX + 1U] = {0};
    char password[WEB_AUTH_PASSWORD_MAX + 1U] = {0};
    char confirmation[WEB_AUTH_PASSWORD_MAX + 1U] = {0};
    esp_err_t error = read_management_form(request, body);
    if (error == ESP_OK) {
        error = read_management_field(body, "username", username,
                                      sizeof(username), true);
    }
    if (error == ESP_OK) {
        error = read_management_field(body, "password", password,
                                      sizeof(password), false);
    }
    if (error == ESP_OK) {
        error = read_management_field(body, "confirm", confirmation,
                                      sizeof(confirmation), false);
    }
    memset(body, 0, sizeof(body));
    if (error != ESP_OK || !username_is_valid(username) ||
        (password[0] != '\0' && !password_is_valid(password)) ||
        strcmp(password, confirmation) != 0) {
        memset(username, 0, sizeof(username));
        memset(password, 0, sizeof(password));
        memset(confirmation, 0, sizeof(confirmation));
        return send_management_error(request, "400 Bad Request",
                                     "invalid_account");
    }
    memset(confirmation, 0, sizeof(confirmation));

    const bool password_change = password[0] != '\0';
    const bool username_change = strcasecmp(username, s_username) != 0;
    if (!password_change && !username_change) {
        memset(username, 0, sizeof(username));
        memset(password, 0, sizeof(password));
        return send_management_error(request, "400 Bad Request", "no_changes");
    }
    for (uint32_t index = 0U; index < s_user_store.count; ++index) {
        if (strcasecmp(username, s_user_store.users[index].username) == 0) {
            memset(username, 0, sizeof(username));
            memset(password, 0, sizeof(password));
            return send_management_error(request, "409 Conflict", "username_exists");
        }
    }

    web_auth_credential_t next_credential = s_credential;
    if (password_change) {
        esp_fill_random(next_credential.salt, sizeof(next_credential.salt));
        next_credential.iterations = WEB_AUTH_KDF_ITERATIONS;
        if (!password_hash(password, next_credential.salt,
                           next_credential.iterations, next_credential.hash)) {
            memset(username, 0, sizeof(username));
            memset(password, 0, sizeof(password));
            memset(&next_credential, 0, sizeof(next_credential));
            return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                       "Password hashing failed.");
        }
    }
    memset(password, 0, sizeof(password));

    nvs_handle_t handle = 0;
    bool handle_open = false;
    error = nvs_open(WEB_AUTH_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (error == ESP_OK) {
        handle_open = true;
        error = nvs_set_blob(handle, WEB_AUTH_CREDENTIAL_KEY,
                             &next_credential, sizeof(next_credential));
    }
    if (error == ESP_OK) {
        error = nvs_set_str(handle, WEB_AUTH_USERNAME_KEY, username);
    }
    if (error == ESP_OK) error = nvs_commit(handle);
    if (handle_open) nvs_close(handle);
    if (error != ESP_OK) {
        memset(username, 0, sizeof(username));
        memset(&next_credential, 0, sizeof(next_credential));
        ESP_LOGE("web_auth", "Could not persist administrator credentials: %s",
                 esp_err_to_name(error));
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not save administrator credentials.");
    }

    (void)strlcpy(s_username, username, sizeof(s_username));
    memset(username, 0, sizeof(username));
    s_credential = next_credential;
    memset(&next_credential, 0, sizeof(next_credential));

    const int64_t now = esp_timer_get_time();
    for (size_t index = 0U; index < WEB_AUTH_SESSION_COUNT; ++index) {
        web_auth_session_t *session = &s_sessions[index];
        if (!session->active || !session->is_admin) continue;
        if (session->session_id == current_session_id) {
            (void)strlcpy(session->username, s_username,
                          sizeof(session->username));
            session->expires_at_us = now + WEB_AUTH_SESSION_TTL_US;
        } else {
            memset(session, 0, sizeof(*session));
        }
    }

    char response[96];
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":true,\"username\":\"%s\"}", s_username);
    return send_json(request, response);
}

esp_err_t web_auth_login_handler(httpd_req_t *request)
{
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }
    if (!s_configured) {
        httpd_resp_set_status(request, "428 Precondition Required");
        return send_json(request, "{\"ok\":false,\"error\":\"setup_required\"}");
    }

    const int64_t now = esp_timer_get_time();
    char source_ip[WEB_AUTH_LOGIN_IP_LEN] = {0};
    if (!web_auth_request_ip_address(request, source_ip)) {
        httpd_resp_set_status(request, "503 Service Unavailable");
        return send_json(request,
                         "{\"ok\":false,\"error\":\"rate_limit_unavailable\"}");
    }
    uint32_t retry_after_seconds = 1U;
    const web_auth_login_rate_result_t rate_result =
        login_rate_check(source_ip, now, &retry_after_seconds);
    if (rate_result == WEB_AUTH_LOGIN_RATE_LOCKED) {
        return send_login_rate_limit_response(
            request, "login_temporarily_locked", retry_after_seconds);
    }
    if (rate_result == WEB_AUTH_LOGIN_RATE_TOO_FAST) {
        return send_login_rate_limit_response(
            request, "login_rate_limited", retry_after_seconds);
    }

    char username[WEB_AUTH_USERNAME_MAX + 1U];
    char password[WEB_AUTH_PASSWORD_MAX + 1U];
    const esp_err_t form_error = read_form(request, username, password);
    if (form_error != ESP_OK ||
        !username_is_valid(username) ||
        strlen(password) > WEB_AUTH_PASSWORD_MAX) {
        memset(password, 0, sizeof(password));
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                   "Invalid login request.");
    }

    const uint8_t *expected_salt = s_credential.salt;
    const uint8_t *expected_hash = s_credential.hash;
    uint32_t expected_iterations = s_credential.iterations;
    const char *canonical_username = s_username;
    bool account_found = strcasecmp(username, s_username) == 0;
    bool is_admin = account_found;

    if (!account_found) {
        for (uint32_t index = 0U; index < s_user_store.count; ++index) {
            const web_auth_user_record_t *user = &s_user_store.users[index];
            if (strcasecmp(username, user->username) == 0) {
                expected_salt = user->salt;
                expected_hash = user->hash;
                expected_iterations = user->iterations;
                canonical_username = user->username;
                account_found = true;
                break;
            }
        }
    }

    ESP_LOGI("web_auth", "Login verification task: core=%d priority=%u",
             xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL));

    /* Notify the display before the intentionally expensive password check. */
    queue_login_event(username, is_admin, WEB_AUTH_LOGIN_EVENT_STARTED);

    uint8_t calculated_hash[WEB_AUTH_HASH_SIZE] = {0};
    const bool hash_ok = password_hash(
        password, expected_salt, expected_iterations, calculated_hash);
    memset(password, 0, sizeof(password));

    const bool valid = account_found && hash_ok &&
        constant_time_equal(calculated_hash, expected_hash,
                            sizeof(calculated_hash));
    memset(calculated_hash, 0, sizeof(calculated_hash));

    if (!valid) {
        login_rate_record_failure(source_ip, esp_timer_get_time(),
                                  &retry_after_seconds);
        queue_login_event(username, is_admin, WEB_AUTH_LOGIN_EVENT_FAILED);
        if (retry_after_seconds > 0U) {
            return send_login_rate_limit_response(
                request, "login_temporarily_locked", retry_after_seconds);
        }
        httpd_resp_set_status(request, "401 Unauthorized");
        return send_json(request, "{\"ok\":false,\"error\":\"invalid_credentials\"}");
    }

    login_rate_record_success(source_ip, esp_timer_get_time());
    if (!create_session(request, canonical_username, is_admin)) {
        httpd_resp_set_status(request, "409 Conflict");
        return send_json(request,
                         "{\"ok\":false,\"error\":\"session_limit_reached\"}");
    }
    const esp_err_t response_error = send_json(request, is_admin
        ? "{\"ok\":true,\"role\":\"admin\"}"
        : "{\"ok\":true,\"role\":\"user\"}");
    if (response_error == ESP_OK) {
        queue_login_event(canonical_username, is_admin,
                          WEB_AUTH_LOGIN_EVENT_SUCCEEDED);
    }
    return response_error;
}

esp_err_t web_auth_logout_handler(httpd_req_t *request)
{
    if (!web_auth_origin_is_same_site(request)) {
        return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN,
                                   "Same-origin HTTP request required.");
    }

    uint8_t token[WEB_AUTH_SESSION_TOKEN_SIZE];
    if (token_from_cookie(request, token)) {
        for (size_t index = 0; index < WEB_AUTH_SESSION_COUNT; ++index) {
            if (s_sessions[index].active &&
                constant_time_equal(s_sessions[index].token, token,
                                    sizeof(token))) {
                memset(&s_sessions[index], 0, sizeof(s_sessions[index]));
                break;
            }
        }
        memset(token, 0, sizeof(token));
    }
    clear_session_cookie(request);
    return send_json(request, "{\"ok\":true}");
}
