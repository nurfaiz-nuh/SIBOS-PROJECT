#ifndef WEB_AUTH_H
#define WEB_AUTH_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WEB_AUTH_LOGIN_USERNAME_LEN 33U

typedef enum {
    WEB_AUTH_LOGIN_EVENT_STARTED = 0,
    WEB_AUTH_LOGIN_EVENT_SUCCEEDED,
    WEB_AUTH_LOGIN_EVENT_FAILED
} web_auth_login_event_state_t;

typedef struct {
    char username[WEB_AUTH_LOGIN_USERNAME_LEN];
    bool administrator;
    web_auth_login_event_state_t state;
} web_auth_login_event_t;

/** Receive the next login notification without blocking. */
bool web_auth_take_login_event(web_auth_login_event_t *event);

esp_err_t web_auth_init(void);
bool web_auth_is_configured(void);
/* Verify a local unlock prompt without creating an HTTP session. */
bool web_auth_verify_admin_password(const char *password);
bool web_auth_request_authenticated(httpd_req_t *request);
bool web_auth_request_is_admin(httpd_req_t *request);
bool web_auth_request_is_owner(httpd_req_t *request);
bool web_auth_peek_is_admin(httpd_req_t *request);
bool web_auth_peek_is_owner(httpd_req_t *request);
const char *web_auth_peek_role_name(httpd_req_t *request);
const char *web_auth_request_username(httpd_req_t *request);
const char *web_auth_peek_username(httpd_req_t *request);
/* Internal client identity and local-management operations. Call management
 * operations from HTTPD context so session/account state remains serialized. */
uint32_t web_auth_peek_session_id(httpd_req_t *request);
bool web_auth_session_is_active(uint32_t session_id);
esp_err_t web_auth_revoke_session(uint32_t session_id);
esp_err_t web_auth_can_revoke_session(httpd_req_t *request,
                                      uint32_t target_session_id);
esp_err_t web_auth_delete_user(const char *username);

esp_err_t web_auth_status_handler(httpd_req_t *request);
esp_err_t web_auth_setup_handler(httpd_req_t *request);
esp_err_t web_auth_login_handler(httpd_req_t *request);
esp_err_t web_auth_logout_handler(httpd_req_t *request);
esp_err_t web_auth_users_handler(httpd_req_t *request);
esp_err_t web_auth_user_create_handler(httpd_req_t *request);
esp_err_t web_auth_user_delete_handler(httpd_req_t *request);
esp_err_t web_auth_user_password_handler(httpd_req_t *request);
esp_err_t web_auth_user_role_handler(httpd_req_t *request);
esp_err_t web_auth_admin_credentials_handler(httpd_req_t *request);

esp_err_t web_auth_require_session(httpd_req_t *request);
esp_err_t web_auth_require_admin_session(httpd_req_t *request);
esp_err_t web_auth_require_owner_session(httpd_req_t *request);
bool web_auth_origin_is_same_site(httpd_req_t *request);

#ifdef __cplusplus
}
#endif

#endif /* WEB_AUTH_H */
