#include "web_server.h"

#include <string.h>

#include "sdkconfig.h"

#ifndef CONFIG_WEB_SERVER_PORT
#define CONFIG_WEB_SERVER_PORT 80
#endif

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

esp_err_t web_server_set_output(bool enabled)
{
    (void)enabled;
    return ESP_ERR_NOT_SUPPORTED;
}
