#include "web_server.h"
#include "web_auth.h"

#include <string.h>

#include "sdkconfig.h"

#ifndef CONFIG_WEB_SERVER_PORT
#define CONFIG_WEB_SERVER_PORT 80
#endif

bool web_auth_take_login_event(web_auth_login_event_t *event)
{
    (void)event;
    return false;
}

esp_err_t web_server_init(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t web_server_start(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t web_server_stop(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t web_server_get_status(web_server_status_t *status)
{
    if (status == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(status, 0, sizeof(*status));
    status->state = WEB_SERVER_STATE_DISABLED;
    status->port = CONFIG_WEB_SERVER_PORT;
    return ESP_OK;
}

esp_err_t web_server_get_clients(web_server_client_t *clients, size_t capacity,
                                 size_t *count)
{
    (void)clients;
    (void)capacity;
    if (count == NULL) return ESP_ERR_INVALID_ARG;
    *count = 0U;
    return ESP_OK;
}

esp_err_t web_server_queue_admin_action(
    const web_server_admin_action_request_t *request)
{
    (void)request;
    return ESP_ERR_NOT_SUPPORTED;
}

bool web_server_take_admin_action_result(
    web_server_admin_action_result_t *result)
{
    (void)result;
    return false;
}

esp_err_t web_server_get_auth_status(bool *configured)
{
    if (configured == NULL) return ESP_ERR_INVALID_ARG;
    *configured = false;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t web_server_set_output(bool enabled)
{
    (void)enabled;
    return ESP_ERR_NOT_SUPPORTED;
}
