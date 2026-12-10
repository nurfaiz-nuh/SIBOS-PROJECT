#include "sd_card.h"
#include "board_config.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"
#include "storage_manager.h"
#define LED_INTERVAL_MS 60000U
#define LED_FIRST_DELAY_MS 1000U
#define LED_LOCK_TIMEOUT_MS 5000U
static const char *TAG = "sd_shared_rgb_led";
static TaskHandle_t s_task_handle;
static bool s_success_reported;
_Static_assert(BOARD_ONBOARD_RGB_LED_GPIO == BOARD_SD_CARD_CS, "Shared RGB LED and SD CS must share GPIO");
static esp_err_t restore_sd_chip_select_gpio(void) {
    esp_err_t err = gpio_reset_pin(BOARD_SD_CARD_CS);
    if (err != ESP_OK) return err;
    err = gpio_set_level(BOARD_SD_CARD_CS, 1);
    if (err != ESP_OK) return err;
    err = gpio_set_direction(BOARD_SD_CARD_CS, GPIO_MODE_OUTPUT);
    if (err != ESP_OK) return err;
    return gpio_set_level(BOARD_SD_CARD_CS, 1);
}
static esp_err_t blank_shared_rgb_led_once(void) {
    esp_err_t err = storage_manager_sd_io_lock(pdMS_TO_TICKS(LED_LOCK_TIMEOUT_MS));
    if (err != ESP_OK) return err;
    led_strip_handle_t strip = NULL;
    bool gpio_claimed = false;
    err = gpio_reset_pin(BOARD_SD_CARD_CS);
    if (err == ESP_OK) gpio_claimed = true;
    if (err == ESP_OK) {
        const led_strip_config_t strip_config = {
            .strip_gpio_num = BOARD_ONBOARD_RGB_LED_GPIO,
            .max_leds = 1,
            .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
            .led_model = LED_MODEL_WS2812,
            .flags = { .invert_out = false },
        };
        const led_strip_rmt_config_t rmt_config = {
            .clk_src = RMT_CLK_SRC_DEFAULT,
            .resolution_hz = 10 * 1000 * 1000,
            .flags = { .with_dma = false },
        };
        err = led_strip_new_rmt_device(&strip_config, &rmt_config, &strip);
        if (err == ESP_OK) { gpio_claimed = true; err = led_strip_clear(strip); }
    }
    if (strip != NULL) {
        esp_err_t del_err = led_strip_del(strip);
        if (err == ESP_OK) err = del_err;
    }
    if (gpio_claimed) {
        esp_err_t restore_err = restore_sd_chip_select_gpio();
        if (err == ESP_OK) err = restore_err;
    }
    storage_manager_sd_io_unlock();
    return err;
}
static void sd_shared_rgb_led_task(void *arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(LED_FIRST_DELAY_MS));
    for (;;) {
        esp_err_t err = blank_shared_rgb_led_once();
        if (err == ESP_OK) {
            if (!s_success_reported) {
                ESP_LOGI(TAG, "led_strip_clear completed; GPIO48 restored as SD CS HIGH");
                s_success_reported = true;
            } else ESP_LOGD(TAG, "led_strip_clear completed; GPIO48 restored as SD CS HIGH");
        } else ESP_LOGW(TAG, "WS2812 blanking failed: %s", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(LED_INTERVAL_MS));
    }
}
esp_err_t sd_shared_rgb_led_start(void) {
    if (s_task_handle != NULL) return ESP_OK;
    BaseType_t result = xTaskCreate(sd_shared_rgb_led_task, "sd_rgb_led", 4096, NULL,
                                    tskIDLE_PRIORITY + 1, &s_task_handle);
    return result == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}