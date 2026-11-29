#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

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

typedef struct {
    web_server_state_t state;
    esp_err_t last_error;
    uint16_t port;
    int gpio_num;
    bool output_on;
    char ip_address[WEB_SERVER_IP_TEXT_LEN];
} web_server_status_t;

/**
 * Initialize the local HTTP service and the BOARD_OPTO_AND_LED output.
 *
 * The service is enabled by default and automatically listens after the
 * Wi-Fi station receives an IPv4 address. The output is initialized OFF.
 */
esp_err_t web_server_init(void);

/** Request that the HTTP service run whenever Wi-Fi STA has an IPv4 address. */
esp_err_t web_server_start(void);

/** Stop the HTTP service and prevent automatic restart until web_server_start(). */
esp_err_t web_server_stop(void);

/** Copy a thread-safe snapshot of the HTTP service and board output state. */
esp_err_t web_server_get_status(web_server_status_t *status);

/** Set the active-high BOARD_OPTO_AND_LED output. */
esp_err_t web_server_set_output(bool enabled);

#ifdef __cplusplus
}
#endif

#endif /* WEB_SERVER_H */
