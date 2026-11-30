#ifndef WEB_AUTH_H
#define WEB_AUTH_H

#include <stdbool.h>

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t web_auth_init(void);
bool web_auth_is_configured(void);
bool web_auth_request_authenticated(httpd_req_t *request);
const char *web_auth_request_username(httpd_req_t *request);
const char *web_auth_peek_username(httpd_req_t *request);

esp_err_t web_auth_status_handler(httpd_req_t *request);
esp_err_t web_auth_setup_handler(httpd_req_t *request);
esp_err_t web_auth_login_handler(httpd_req_t *request);
esp_err_t web_auth_logout_handler(httpd_req_t *request);

esp_err_t web_auth_require_session(httpd_req_t *request);
bool web_auth_origin_is_same_site(httpd_req_t *request);

#ifdef __cplusplus
}
#endif

#endif /* WEB_AUTH_H */
