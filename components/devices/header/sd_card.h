#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "sdmmc_cmd.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t sd_card_mount(const char *mount_point, bool format_if_mount_failed);
esp_err_t sd_card_unmount(void);
sdmmc_card_t *sd_card_get_handle(void);
bool sd_card_is_mounted(void);

#ifdef __cplusplus
}
#endif
