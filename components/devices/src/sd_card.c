#include "sd_card.h"
#include <stdio.h>
#include "board_config.h"
#include "driver/spi_master.h"
#include "driver/sdspi_host.h"
#include "esp_vfs_fat.h"
#include "esp_log.h"

static const char *TAG = "sd_card";
static sdmmc_card_t *s_card;
static char s_mount_point[32];

esp_err_t sd_card_mount(const char *mount_point, bool format_if_mount_failed)
{
    if (!mount_point || !mount_point[0]) return ESP_ERR_INVALID_ARG;
    if (s_card) return ESP_ERR_INVALID_STATE;
    if (BOARD_SPI3_SCLK == BOARD_PIN_NC || BOARD_SPI3_MOSI == BOARD_PIN_NC ||
        BOARD_SPI3_MISO == BOARD_PIN_NC || BOARD_SD_CARD_CS == BOARD_PIN_NC)
        return ESP_ERR_INVALID_STATE;

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = BOARD_SPI3_MOSI,
        .miso_io_num = BOARD_SPI3_MISO,
        .sclk_io_num = BOARD_SPI3_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };
    esp_err_t err = spi_bus_initialize(SPI3_HOST, &bus_cfg, SDSPI_DEFAULT_DMA);
    if (err != ESP_OK) return err;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI3_HOST;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI3_HOST;
    slot.gpio_cs = BOARD_SD_CARD_CS;

    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = format_if_mount_failed,
        .max_files = 5,
        .allocation_unit_size = 16 * 1024,
    };
    err = esp_vfs_fat_sdspi_mount(mount_point, &host, &slot, &mount_cfg, &s_card);
    if (err != ESP_OK) {
        spi_bus_free(SPI3_HOST);
        return err;
    }
    snprintf(s_mount_point, sizeof(s_mount_point), "%s", mount_point);
    ESP_LOGI(TAG, "Mounted SD card at %s", s_mount_point);
    return ESP_OK;
}

esp_err_t sd_card_unmount(void)
{
    if (!s_card) return ESP_OK;
    esp_err_t err = esp_vfs_fat_sdcard_unmount(s_mount_point, s_card);
    if (err == ESP_OK) {
        s_card = NULL;
        s_mount_point[0] = '\0';
        spi_bus_free(SPI3_HOST);
    }
    return err;
}

sdmmc_card_t *sd_card_get_handle(void) { return s_card; }
bool sd_card_is_mounted(void) { return s_card != NULL; }
