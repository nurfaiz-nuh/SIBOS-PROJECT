#include "web_server.h"
#include "web_auth.h"

#include <string.h>

#include "project_config.h"


bool web_auth_take_login_event(web_auth_login_event_t *event)
{
    (void)event;
    return false;
}

/* Authentication is unavailable when the HTTP web server is disabled.
 * Keep shared storage/LVGL callers linkable while failing closed. */
bool web_auth_is_configured(void)
{
    return false;
}

bool web_auth_nvs_pin_is_configured(void)
{
    return false;
}

bool web_auth_verify_nvs_pin(const char *pin)
{
    (void)pin;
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
    status->port = SIBOS_CFG_WEB_SERVER_PORT;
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

esp_err_t web_server_nudge_visitor(uint32_t visitor_id)
{
    (void)visitor_id;
    return ESP_ERR_NOT_SUPPORTED;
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

esp_err_t web_server_set_output_with_result(bool enabled, bool *state_changed)
{
    (void)enabled;
    if (state_changed != NULL) *state_changed = false;
    return ESP_ERR_NOT_SUPPORTED;
}
