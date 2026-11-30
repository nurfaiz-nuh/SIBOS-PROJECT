#include "web_auth.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "esp_random.h"
#include "esp_timer.h"
#include "psa/crypto.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define WEB_AUTH_NVS_NAMESPACE       "yotta_auth"
#define WEB_AUTH_CREDENTIAL_KEY     "credential"
#define WEB_AUTH_USERNAME_KEY       "username"
#define WEB_AUTH_SALT_SIZE           16U
#define WEB_AUTH_HASH_SIZE           32U
#define WEB_AUTH_PASSWORD_MIN        12U
#define WEB_AUTH_PASSWORD_MAX        128U
#define WEB_AUTH_USERNAME_MAX        32U
#define WEB_AUTH_FORM_MAX            512U
#define WEB_AUTH_SESSION_COUNT       4U
#define WEB_AUTH_SESSION_TOKEN_SIZE  32U
#define WEB_AUTH_SESSION_TTL_US      (8LL * 60LL * 60LL * 1000000LL)
#define WEB_AUTH_KDF_ITERATIONS      60000U
#define WEB_AUTH_LOGIN_MAX_FAILURES  5U
#define WEB_AUTH_LOCKOUT_US          (30LL * 1000000LL)

typedef struct {
    uint8_t salt[WEB_AUTH_SALT_SIZE];
    uint8_t hash[WEB_AUTH_HASH_SIZE];
    uint32_t iterations;
} web_auth_credential_t;

typedef struct {
    bool active;
    uint8_t token[WEB_AUTH_SESSION_TOKEN_SIZE];
    char username[WEB_AUTH_USERNAME_MAX + 1U];
    int64_t expires_at_us;
} web_auth_session_t;

static web_auth_credential_t s_credential;
static char s_username[WEB_AUTH_USERNAME_MAX + 1U];
static web_auth_session_t s_sessions[WEB_AUTH_SESSION_COUNT];
/* ESP-IDF retains response-header value pointers until the response is sent. */
static char s_session_cookie_header[160];
static bool s_initialized;
static bool s_configured;
static uint32_t s_failed_logins;
static int64_t s_lockout_until_us;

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
            /* One RTOS tick lets IDLE0 and other ready tasks run. */
            vTaskDelay(1);
        }
    }

    (void)psa_destroy_key(password_key);
    memset(salt_block, 0, sizeof(salt_block));
    memset(u, 0, sizeof(u));
    memset(next_u, 0, sizeof(next_u));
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
    const size_t length = strlen(username);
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

esp_err_t web_auth_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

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
    nvs_close(handle);

    if (error == ESP_OK) {
        s_initialized = true;
    }
    return error;
}

bool web_auth_is_configured(void)
{
    return s_configured;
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

esp_err_t web_auth_require_session(httpd_req_t *request)
{
    if (web_auth_request_authenticated(request)) {
        return ESP_OK;
    }

    httpd_resp_set_status(request, "401 Unauthorized");
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request,
                              "{\"ok\":false,\"error\":\"authentication_required\"}");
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

static bool create_session(httpd_req_t *request)
{
    web_auth_session_t *slot = NULL;
    const int64_t now = esp_timer_get_time();
    for (size_t index = 0; index < WEB_AUTH_SESSION_COUNT; ++index) {
        if (!s_sessions[index].active ||
            s_sessions[index].expires_at_us <= now) {
            slot = &s_sessions[index];
            break;
        }
    }
    if (slot == NULL) {
        slot = &s_sessions[0];
        for (size_t index = 1; index < WEB_AUTH_SESSION_COUNT; ++index) {
            if (s_sessions[index].expires_at_us < slot->expires_at_us) {
                slot = &s_sessions[index];
            }
        }
    }

    memset(slot, 0, sizeof(*slot));
    esp_fill_random(slot->token, sizeof(slot->token));
    slot->active = true;
    slot->expires_at_us = now + WEB_AUTH_SESSION_TTL_US;
    (void)strlcpy(slot->username, s_username, sizeof(slot->username));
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
    char response[128];
    (void)snprintf(response, sizeof(response),
                   "{\"configured\":%s,\"authenticated\":%s,\"username\":\"%s\"}",
                   s_configured ? "true" : "false",
                   username[0] != '\0' ? "true" : "false",
                   username);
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
    (void)create_session(request);
    return send_json(request, "{\"ok\":true}");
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
    if (now < s_lockout_until_us) {
        httpd_resp_set_status(request, "429 Too Many Requests");
        return send_json(request, "{\"ok\":false,\"error\":\"login_temporarily_locked\"}");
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

    uint8_t calculated_hash[WEB_AUTH_HASH_SIZE] = {0};
    const bool hash_ok = password_hash(
        password, s_credential.salt, s_credential.iterations, calculated_hash);
    memset(password, 0, sizeof(password));

    const bool valid = hash_ok &&
        strcmp(username, s_username) == 0 &&
        constant_time_equal(calculated_hash, s_credential.hash,
                            sizeof(calculated_hash));
    memset(calculated_hash, 0, sizeof(calculated_hash));

    if (!valid) {
        s_failed_logins++;
        if (s_failed_logins >= WEB_AUTH_LOGIN_MAX_FAILURES) {
            s_failed_logins = 0;
            s_lockout_until_us = now + WEB_AUTH_LOCKOUT_US;
        }
        httpd_resp_set_status(request, "401 Unauthorized");
        return send_json(request, "{\"ok\":false,\"error\":\"invalid_credentials\"}");
    }

    s_failed_logins = 0;
    s_lockout_until_us = 0;
    (void)create_session(request);
    return send_json(request, "{\"ok\":true}");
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
