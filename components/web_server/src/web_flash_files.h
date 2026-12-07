#ifndef WEB_FLASH_FILES_H
#define WEB_FLASH_FILES_H

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t web_flash_files_register(httpd_handle_t server);

#ifdef __cplusplus
}
#endif

#endif /* WEB_FLASH_FILES_H */
