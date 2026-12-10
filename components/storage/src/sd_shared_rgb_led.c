#include "sd_card.h"
#include "board_config.h"
#include "driver/gpio.h"
#include "driver/rmt_common.h"
#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "storage_manager.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LED_INTERVAL_MS       60000U
#define LED_FIRST_DELAY_MS     1000U
#define LED_LOCK_TIMEOUT_MS    5000U
#define LED_RMT_RESOLUTION_HZ  20000000U
#define LED_RESET_HOLD_MS      1U
#define LED_RMT_MEM_SYMBOLS    64U
#define LED_TX_TIMEOUT_MS      100U

static const char *TAG = "sd_shared_rgb_led";
static TaskHandle_t s_task_handle;
static bool s_success_reported;

_Static_assert(BOARD_ONBOARD_RGB_LED_GPIO == BOARD_SD_CARD_CS,
               "The shared RGB LED must use the configured SD-card CS pin");

static esp_err_t restore_sd_chip_select_gpio(void)
{
    esp_err_t error = gpio_reset_pin(BOARD_SD_CARD_CS);
    if (error != ESP_OK) return error;
    /* Preload HIGH before enabling output, then leave the SD deselected. */
    error = gpio_set_level(BOARD_SD_CARD_CS, 1U);
    if (error != ESP_OK) return error;
    error = gpio_set_direction(BOARD_SD_CARD_CS, GPIO_MODE_OUTPUT);
    if (error != ESP_OK) return error;
    return gpio_set_level(BOARD_SD_CARD_CS, 1U);
}

static esp_err_t blank_shared_rgb_led_once(void)
{
    /* This mutex serializes all application SD/FATFS operations. */
    esp_err_t error = storage_manager_sd_io_lock(
        pdMS_TO_TICKS(LED_LOCK_TIMEOUT_MS));
    if (error != ESP_OK) return error;

    rmt_channel_handle_t channel = NULL;
    rmt_encoder_handle_t encoder = NULL;
    bool channel_enabled = false;
    bool gpio_released = false;

    /* CS is pulled HIGH by gpio_reset_pin while SPI3 is guaranteed idle. */
    error = gpio_reset_pin(BOARD_SD_CARD_CS);
    if (error == ESP_OK) gpio_released = true;

    if (error == ESP_OK) {
        const rmt_tx_channel_config_t channel_config = {
            .gpio_num = BOARD_ONBOARD_RGB_LED_GPIO,
            .clk_src = RMT_CLK_SRC_DEFAULT,
            .resolution_hz = LED_RMT_RESOLUTION_HZ,
            .mem_block_symbols = LED_RMT_MEM_SYMBOLS,
            .trans_queue_depth = 1U,
            /* WS2812 data idles LOW; HIGH is reserved for SD chip-select. */
            .flags = { .init_level = 0U },
        };
        error = rmt_new_tx_channel(&channel_config, &channel);
    }

    if (error == ESP_OK) {
        const rmt_bytes_encoder_config_t encoder_config = {
            /* 20 MHz: T0H=0.40 us, T0L=0.85 us; T1H=0.80 us, T1L=0.45 us. */
            .bit0 = { .duration0 = 8U, .level0 = 1U,
                      .duration1 = 17U, .level1 = 0U },
            .bit1 = { .duration0 = 16U, .level0 = 1U,
                      .duration1 = 9U, .level1 = 0U },
            .flags = { .msb_first = 1U },
        };
        error = rmt_new_bytes_encoder(&encoder_config, &encoder);
    }

    if (error == ESP_OK) {
        error = rmt_enable(channel);
        channel_enabled = error == ESP_OK;
    }

    if (error == ESP_OK) {
        /* One WS2812 pixel in GRB order: zero red, green and blue. */
        const uint8_t black_grb[3] = {0U, 0U, 0U};
        const rmt_transmit_config_t transmit_config = {
            .loop_count = 0,
            .flags = { .eot_level = 0U },
        };
        error = rmt_transmit(channel, encoder, black_grb,
                             sizeof(black_grb), &transmit_config);
        if (error == ESP_OK) {
            error = rmt_tx_wait_all_done(channel, (int)LED_TX_TIMEOUT_MS);
        }
        if (error == ESP_OK) {
            /* Keep the RMT output LOW for the WS2812 reset/latch interval. */
            vTaskDelay(pdMS_TO_TICKS(LED_RESET_HOLD_MS));
        }
    }

    if (channel_enabled) {
        const esp_err_t disable_error = rmt_disable(channel);
        if (error == ESP_OK && disable_error != ESP_OK) error = disable_error;
    }
    if (encoder != NULL) {
        const esp_err_t encoder_error = rmt_del_encoder(encoder);
        if (error == ESP_OK && encoder_error != ESP_OK) error = encoder_error;
    }
    if (channel != NULL) {
        const esp_err_t channel_error = rmt_del_channel(channel);
        if (error == ESP_OK && channel_error != ESP_OK) error = channel_error;
    }

    /* Always restore CS, including if RMT setup or transmission failed. */
    if (gpio_released || channel != NULL) {
        const esp_err_t restore_error = restore_sd_chip_select_gpio();
        if (error == ESP_OK && restore_error != ESP_OK) error = restore_error;
    }

    storage_manager_sd_io_unlock();
    return error;
}

static void sd_shared_rgb_led_task(void *argument)
{
    (void)argument;
    vTaskDelay(pdMS_TO_TICKS(LED_FIRST_DELAY_MS));
    for (;;) {
        const esp_err_t error = blank_shared_rgb_led_once();
        if (error == ESP_OK) {
            if (!s_success_reported) {
                ESP_LOGI(TAG, "WS2812 black frame sent; GPIO48 restored as SD CS HIGH");
                s_success_reported = true;
            } else {
                ESP_LOGD(TAG, "WS2812 black frame sent; GPIO48 restored as SD CS HIGH");
            }
        } else {
            ESP_LOGW(TAG, "Skipped/failed WS2812 blanking cycle: %s",
                     esp_err_to_name(error));
        }
        vTaskDelay(pdMS_TO_TICKS(LED_INTERVAL_MS));
    }
}

esp_err_t sd_shared_rgb_led_start(void)
{
    if (s_task_handle != NULL) return ESP_OK;
    const BaseType_t result = xTaskCreate(
        sd_shared_rgb_led_task, "sd_rgb_led", 3072U, NULL,
        tskIDLE_PRIORITY + 1U, &s_task_handle);
    return result == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
