#include "sd_card.h"

#include <stdint.h>
#include <stdio.h>

#include "board_config.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/sdspi_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "soc/soc_caps.h"

#define SD_CARD_DMA_BUFFER_SIZE 512U
#define SD_CARD_DMA_BUFFER_ALIGNMENT 64U
static const char *TAG = "sd_card";
static sdmmc_card_t *s_card;
static char s_mount_point[32];

/*
 * Keep one 64-byte-aligned heap allocation so ESP-IDF's SDMMC layer can query its
 * allocated size with heap_caps_get_allocated_size(). A static DMA_ATTR array
 * is not suitable for that v6.1 code path.
 * On ESP32-S3, aligned PSRAM buffers are DMA-accessible, although IDF 6.1
 * removes MALLOC_CAP_DMA from the heap request because no PSRAM region is
 * registered with both MALLOC_CAP_SPIRAM and MALLOC_CAP_DMA.
 */
static uint8_t *s_dma_buffer;

static void sd_card_log_dma_heap(const char *stage)
{
    const uint32_t internal_dma_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
    const uint32_t spiram_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    const uint32_t internal_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

    ESP_LOGI(TAG,
             "%s heap: internal-DMA free=%u largest=%u minimum=%u; "
             "PSRAM free=%u largest=%u; internal free=%u largest=%u",
             stage,
             (unsigned)heap_caps_get_free_size(internal_dma_caps),
             (unsigned)heap_caps_get_largest_free_block(internal_dma_caps),
             (unsigned)heap_caps_get_minimum_free_size(internal_dma_caps),
             (unsigned)heap_caps_get_free_size(spiram_caps),
             (unsigned)heap_caps_get_largest_free_block(spiram_caps),
             (unsigned)heap_caps_get_free_size(internal_caps),
             (unsigned)heap_caps_get_largest_free_block(internal_caps));
}

esp_err_t sd_card_prepare(void)
{
    if (s_dma_buffer != NULL) {
        return ESP_OK;
    }

    sd_card_log_dma_heap("before SD buffer reservation");
#if defined(SOC_PSRAM_DMA_CAPABLE) && SOC_PSRAM_DMA_CAPABLE
    /*
     * ESP32-S3 supports DMA access to suitably aligned PSRAM. IDF 6.1
     * strips MALLOC_CAP_DMA when MALLOC_CAP_SPIRAM is also requested because
     * its PSRAM heap region is not tagged with both capabilities. The aligned
     * sector buffer therefore stays out of scarce internal DMA heap; SDSPI
     * still uses its own internal DMA scratch buffer for SPI transactions.
     */
    s_dma_buffer = heap_caps_aligned_alloc(
        SD_CARD_DMA_BUFFER_ALIGNMENT, SD_CARD_DMA_BUFFER_SIZE,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (s_dma_buffer == NULL) {
        ESP_LOGE(TAG,
                 "Could not reserve %u-byte DMA-capable PSRAM buffer "
                 "(PSRAM free=%u largest=%u)",
                 (unsigned)SD_CARD_DMA_BUFFER_SIZE,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG,
             "Reserved %u-byte DMA-capable SD sector buffer in PSRAM at %p",
             (unsigned)SD_CARD_DMA_BUFFER_SIZE, (void *)s_dma_buffer);
#else
    /* Conservative fallback for targets without PSRAM DMA support. */
    s_dma_buffer = heap_caps_aligned_alloc(
        SD_CARD_DMA_BUFFER_ALIGNMENT, SD_CARD_DMA_BUFFER_SIZE,
        MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (s_dma_buffer == NULL) {
        ESP_LOGE(TAG, "Could not reserve %u-byte internal DMA SD buffer",
                 (unsigned)SD_CARD_DMA_BUFFER_SIZE);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGW(TAG,
             "Target has no PSRAM-DMA support; SD sector buffer uses internal DMA memory");
#endif
    sd_card_log_dma_heap("after SD buffer reservation");
    return ESP_OK;
}

static esp_err_t sd_card_release_cs_gpio(void)
{
    /*
     * GPIO48 is the configured SD CS pin and may also be routed to the
     * onboard RGB/NeoPixel data input on this board family. No LED-strip
     * driver is initialized by this application, so reset the GPIO itself
     * before SDSPI claims it. gpio_reset_pin() also revokes the SDK's
     * software reservation for this pin.
     *
     * The LED remains physically connected; this only releases its GPIO
     * configuration/ownership so the SD card can use the signal.
     */
    const uint64_t pin_mask = UINT64_C(1) << (uint32_t)BOARD_SD_CARD_CS;

    ESP_LOGI(TAG, "Releasing GPIO%d for SD-card chip select",
             (int)BOARD_SD_CARD_CS);
    gpio_dump_io_configuration(stdout, pin_mask);

    const esp_err_t error = gpio_reset_pin(BOARD_SD_CARD_CS);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not reset SD CS GPIO%d: %s",
                 (int)BOARD_SD_CARD_CS, esp_err_to_name(error));
        return error;
    }

    gpio_dump_io_configuration(stdout, pin_mask);
    return ESP_OK;
}

esp_err_t sd_card_mount(const char *mount_point, bool format_if_mount_failed)
{
    if (mount_point == NULL || mount_point[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_card != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (BOARD_SPI3_SCLK == BOARD_PIN_NC || BOARD_SPI3_MOSI == BOARD_PIN_NC ||
        BOARD_SPI3_MISO == BOARD_PIN_NC || BOARD_SD_CARD_CS == BOARD_PIN_NC) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t error = sd_card_prepare();
    if (error != ESP_OK) {
        return error;
    }

    sd_card_log_dma_heap("before SPI3 initialization");

    error = sd_card_release_cs_gpio();
    if (error != ESP_OK) {
        return error;
    }

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = BOARD_SPI3_MOSI,
        .miso_io_num = BOARD_SPI3_MISO,
        .sclk_io_num = BOARD_SPI3_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };

    error = spi_bus_initialize(SPI3_HOST, &bus_cfg, SDSPI_DEFAULT_DMA);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "SPI3 bus initialization failed: %s",
                 esp_err_to_name(error));
        return error;
    }

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI3_HOST;
    /* Keep the SDSPI_HOST_DEFAULT() 20 MHz maximum used by the last
     * successful mount. The driver still probes the card at 400 kHz. */
    host.dma_aligned_buffer = s_dma_buffer;
    host.unaligned_multi_block_rw_max_chunk_size = 1U;

    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI3_HOST;
    slot.gpio_cs = BOARD_SD_CARD_CS;

    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = format_if_mount_failed,
        .max_files = 5,
        .allocation_unit_size = 16 * 1024,
    };

    sd_card_log_dma_heap("before FATFS mount");
    error = esp_vfs_fat_sdspi_mount(
        mount_point, &host, &slot, &mount_cfg, &s_card);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "SDSPI/FATFS mount failed: %s", esp_err_to_name(error));

        /*
         * ESP-IDF's failed SDSPI initialization removes the SPI device, but
         * its deinit path configures the CS pin as input without revoking the
         * GPIO driver's reservation. Release the bus and explicitly reset CS
         * so a later retry starts from an unowned GPIO state.
         */
        const esp_err_t bus_error = spi_bus_free(SPI3_HOST);
        if (bus_error != ESP_OK) {
            ESP_LOGW(TAG, "SPI3 bus cleanup after failed mount: %s",
                     esp_err_to_name(bus_error));
        }
        const esp_err_t cs_error = gpio_reset_pin(BOARD_SD_CARD_CS);
        if (cs_error != ESP_OK) {
            ESP_LOGW(TAG, "Could not release SD CS GPIO%d after failed mount: %s",
                     (int)BOARD_SD_CARD_CS, esp_err_to_name(cs_error));
        } else {
            ESP_LOGI(TAG, "Released SD CS GPIO%d after failed mount; retry is safe",
                     (int)BOARD_SD_CARD_CS);
        }
        return error;
    }

    (void)snprintf(s_mount_point, sizeof(s_mount_point), "%s", mount_point);
    ESP_LOGI(TAG, "Mounted SD card at %s", s_mount_point);
    sdmmc_card_print_info(stdout, s_card);
    sd_card_log_dma_heap("after FATFS mount");
    return ESP_OK;
}

esp_err_t sd_card_unmount(void)
{
    if (s_card == NULL) {
        return ESP_OK;
    }

    const esp_err_t error =
        esp_vfs_fat_sdcard_unmount(s_mount_point, s_card);
    if (error == ESP_OK) {
        s_card = NULL;
        s_mount_point[0] = '\0';
        const esp_err_t bus_error = spi_bus_free(SPI3_HOST);
        if (bus_error != ESP_OK) {
            ESP_LOGW(TAG, "SPI3 bus release failed: %s",
                     esp_err_to_name(bus_error));
            return bus_error;
        }
    }
    return error;
}

sdmmc_card_t *sd_card_get_handle(void)
{
    return s_card;
}

bool sd_card_is_mounted(void)
{
    return s_card != NULL;
}
