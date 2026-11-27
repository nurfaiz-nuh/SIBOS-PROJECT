#include "ds3231_device.h"
#include "devices_bus.h"
#include "main.h"
#include "driver/gpio.h"

static ds3231_handle_t s_rtc;

esp_err_t ds3231_device_init(bool enable_1hz_sqw)
{
    if (s_rtc) return ESP_ERR_INVALID_STATE;
    esp_err_t err = devices_i2c_init();
    if (err != ESP_OK) return err;
    err = ds3231_create(devices_i2c_get_handle(), &s_rtc);
    if (err != ESP_OK) return err;

    if (enable_1hz_sqw) {
        if (BOARD_RTC_SQW == BOARD_PIN_NC) {
            ds3231_delete(s_rtc);
            s_rtc = NULL;
            return ESP_ERR_INVALID_STATE;
        }
        err = ds3231_squarewave_set_freq(s_rtc, DS3231_FREQ_1HZ);
        if (err == ESP_OK) err = ds3231_squarewave_enable(s_rtc);
        if (err == ESP_OK) {
            const gpio_config_t sqw_cfg = {
                .pin_bit_mask = 1ULL << BOARD_RTC_SQW,
                .mode = GPIO_MODE_INPUT,
                .pull_up_en = GPIO_PULLUP_DISABLE,
                .pull_down_en = GPIO_PULLDOWN_DISABLE,
                .intr_type = GPIO_INTR_DISABLE,
            };
            err = gpio_config(&sqw_cfg);
        }
        if (err != ESP_OK) { ds3231_delete(s_rtc); s_rtc = NULL; return err; }
    }
    return ESP_OK;
}

esp_err_t ds3231_device_deinit(void)
{
    if (!s_rtc) return ESP_OK;
    ds3231_delete(s_rtc);
    s_rtc = NULL;
    return ESP_OK;
}

esp_err_t ds3231_device_get_time(struct tm *out)
{
    if (!s_rtc || !out) return ESP_ERR_INVALID_STATE;
    return ds3231_get_time(s_rtc, out, NULL);
}

esp_err_t ds3231_device_set_time(const struct tm *value)
{
    if (!s_rtc || !value) return ESP_ERR_INVALID_ARG;
    return ds3231_set_time(s_rtc, *value, DS3231_TIME_FORMAT_24H);
}

esp_err_t ds3231_device_get_temperature(float *out_c)
{
    if (!s_rtc || !out_c) return ESP_ERR_INVALID_STATE;
    return ds3231_get_temperature(s_rtc, out_c);
}

ds3231_handle_t ds3231_device_get_handle(void) { return s_rtc; }
