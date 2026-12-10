#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the weather worker and registers the authenticated weather APIs. */
esp_err_t web_weather_register(httpd_handle_t server);

#ifdef __cplusplus
}
#endif
