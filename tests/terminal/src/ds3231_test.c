#include "ds3231_test.h"

#include "ds3231_device.h"
#include "terminal_test_common.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

static const char *TAG = "test_ds3231";
static bool s_started;

esp_err_t ds3231_test_start(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

#if defined(CONFIG_DEVICES_ENABLE_DS3231_SQW) && CONFIG_DEVICES_ENABLE_DS3231_SQW
    const bool enable_sqw = true;
#else
    const bool enable_sqw = false;
#endif

    err = ds3231_device_init(enable_sqw);
    if (err == ESP_OK) {
        s_started = true;
        ESP_LOGI(TAG, "DS3231 initialized (1 Hz SQW %s)",
                 enable_sqw ? "enabled" : "disabled");
    } else {
        ESP_LOGE(TAG, "DS3231 initialization failed: %s", esp_err_to_name(err));
    }

    terminal_test_lock_give();
    return err;
}

esp_err_t ds3231_test_poll(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (!s_started) {
        terminal_test_lock_give();
        return ESP_ERR_INVALID_STATE;
    }

    struct tm now = {0};
    float temperature_c = 0.0f;
    esp_err_t time_err = ds3231_device_get_time(&now);
    esp_err_t temp_err = ds3231_device_get_temperature(&temperature_c);

    if (time_err == ESP_OK) {
        ESP_LOGI(TAG, "RTC %04d-%02d-%02d %02d:%02d:%02d",
                 now.tm_year + 1900, now.tm_mon + 1, now.tm_mday,
                 now.tm_hour, now.tm_min, now.tm_sec);
    } else {
        ESP_LOGW(TAG, "DS3231 time read failed: %s", esp_err_to_name(time_err));
    }

    if (temp_err == ESP_OK) {
        ESP_LOGI(TAG, "Temperature %.2f C", temperature_c);
    } else {
        ESP_LOGW(TAG, "DS3231 temperature read failed: %s", esp_err_to_name(temp_err));
    }

    err = (time_err != ESP_OK) ? time_err : temp_err;
    device_data_snapshot_t snapshot;
    if (terminal_test_snapshot_load(&snapshot) == ESP_OK) {
        snapshot.rtc_time_valid = (time_err == ESP_OK);
        snapshot.rtc_temperature_valid = (temp_err == ESP_OK);
        snapshot.rtc_last_error = err;
        snapshot.rtc_status = (err == ESP_OK)
                                  ? DEVICE_STATUS_READY
                                  : DEVICE_STATUS_RECOVERING;
        if (time_err == ESP_OK) snapshot.date_time = now;
        if (temp_err == ESP_OK) snapshot.rtc_temperature_c = temperature_c;
        if (err == ESP_OK) {
            snapshot.rtc_last_success_us = esp_timer_get_time();
            snapshot.rtc_consecutive_failures = 0;
        } else {
            snapshot.rtc_consecutive_failures++;
        }
        esp_err_t publish_err = terminal_test_snapshot_publish(&snapshot);
        if (publish_err != ESP_OK) {
            ESP_LOGD(TAG, "Could not publish DS3231 snapshot: %s",
                     esp_err_to_name(publish_err));
        }
    }
    terminal_test_lock_give();
    return err;
}

esp_err_t ds3231_test_stop(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (!s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    err = ds3231_device_deinit();
    if (err == ESP_OK) {
        s_started = false;
        ESP_LOGI(TAG, "DS3231 stopped");
    }
    terminal_test_lock_give();
    return err;
}

bool ds3231_test_is_started(void)
{
    if (terminal_test_lock_take() != ESP_OK) return false;
    bool started = s_started;
    terminal_test_lock_give();
    return started;
}
