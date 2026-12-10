#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "sdmmc_cmd.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Reserve the one-sector internal DMA bounce buffer early during startup. */
esp_err_t sd_card_prepare(void);
/* Start the periodic WS2812 blanking task that shares the SD CS pin. */
esp_err_t sd_shared_rgb_led_start(void);
esp_err_t sd_card_mount(const char *mount_point, bool format_if_mount_failed);
esp_err_t sd_card_unmount(void);
sdmmc_card_t *sd_card_get_handle(void);
bool sd_card_is_mounted(void);

#ifdef __cplusplus
}
#endif
