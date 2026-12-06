#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "esp_err.h"
#include "web_session_limits.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WEB_SERVER_IP_TEXT_LEN 16

typedef enum {
    WEB_SERVER_STATE_DISABLED = 0,
    WEB_SERVER_STATE_STOPPED,
    WEB_SERVER_STATE_WAITING_FOR_WIFI,
    WEB_SERVER_STATE_RUNNING,
    WEB_SERVER_STATE_ERROR,
} web_server_state_t;

#define WEB_SERVER_AUTH_CLIENT_LIMIT WEB_AUTH_SESSION_LIMIT
#define WEB_SERVER_VISITOR_CLIENT_LIMIT 4U
#define WEB_SERVER_CLIENT_LIMIT (WEB_SERVER_AUTH_CLIENT_LIMIT + WEB_SERVER_VISITOR_CLIENT_LIMIT)
/* Maximum textual IPv6 address length (45 chars) plus the NUL terminator. */
#define WEB_SERVER_CLIENT_IP_LEN 46U
#define WEB_SERVER_CLIENT_BROWSER_LEN 32U
#define WEB_SERVER_CLIENT_USERNAME_LEN 33U
#define WEB_SERVER_CLIENT_ROLE_LEN 9U

typedef struct {
    char ip_address[WEB_SERVER_CLIENT_IP_LEN];
    char browser[WEB_SERVER_CLIENT_BROWSER_LEN];
    char username[WEB_SERVER_CLIENT_USERNAME_LEN];
    char role[WEB_SERVER_CLIENT_ROLE_LEN];
    /* Opaque RAM-only identifier; never serialize the session cookie/token. */
    uint32_t session_id;
    /* Temporary ID for one grouped unauthenticated visitor row. */
    uint32_t visitor_id;
    /* Incremented whenever an administrator nudges this visitor. */
    uint32_t nudge_sequence;
    /* Last accepted login-page nudge poll, in wrapping milliseconds. */
    uint32_t nudge_poll_ms;
    uint32_t request_count;
    uint32_t last_seen_seconds;
    bool authenticated;
    bool administrator;
    bool active;
} web_server_client_t;

typedef enum {
    WEB_SERVER_ADMIN_ACTION_REVOKE_SESSION = 0,
    WEB_SERVER_ADMIN_ACTION_DELETE_USER
} web_server_admin_action_type_t;

typedef struct {
    uint32_t request_id;
    web_server_admin_action_type_t type;
    uint32_t session_id;
    char username[WEB_SERVER_CLIENT_USERNAME_LEN];
} web_server_admin_action_request_t;

typedef struct {
    uint32_t request_id;
    esp_err_t result;
} web_server_admin_action_result_t;

typedef struct {
    web_server_state_t state;
    esp_err_t last_error;
    uint16_t port;
    int gpio_num;
    bool output_on;
    bool switch_on;
    bool switch_valid;
    bool switch_boot_lockout;
    char output_source[12];
    char ip_address[WEB_SERVER_IP_TEXT_LEN];
} web_server_status_t;

/**
 * Initialize the local HTTP service.
 *
 * The service is enabled by default and listens on the available STA address
 * or recovery Soft-AP address (192.168.4.1). The shared control_manager owns
 * BOARD_OPTO_AND_LED and initializes it OFF before this service starts.
 */
esp_err_t web_server_init(void);

/** Request that HTTP runs whenever the STA or recovery AP has an IPv4 address. */
esp_err_t web_server_start(void);

/** Stop the HTTP service and prevent automatic restart until web_server_start(). */
esp_err_t web_server_stop(void);

/** Copy a thread-safe snapshot of the HTTP service and board output state. */
esp_err_t web_server_get_status(web_server_status_t *status);

/** Copy the bounded list of recently observed HTTP clients. */
esp_err_t web_server_get_clients(web_server_client_t *clients, size_t capacity,
                                 size_t *count);

/** Send a login-page sound nudge to an active unauthenticated visitor row. */
esp_err_t web_server_nudge_visitor(uint32_t visitor_id);

/** Queue one local touchscreen administrator action in HTTPD context. */
esp_err_t web_server_queue_admin_action(
    const web_server_admin_action_request_t *request);

/** Read the completion of the most recently queued administrator action. */
bool web_server_take_admin_action_result(
    web_server_admin_action_result_t *result);

/** Read whether the persistent administrator account has been initialized. */
esp_err_t web_server_get_auth_status(bool *configured);

/** Set the active-high BOARD_OPTO_AND_LED output through control_manager. */
esp_err_t web_server_set_output(bool enabled);

/** Set the output and report whether the requested state actually changed. */
esp_err_t web_server_set_output_with_result(bool enabled, bool *state_changed);

#ifdef __cplusplus
}
#endif

#endif /* WEB_SERVER_H */
