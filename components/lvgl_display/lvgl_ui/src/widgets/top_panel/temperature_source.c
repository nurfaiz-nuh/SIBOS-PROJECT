#include "widgets/top_panel/temperature_source.h"

#include "device_data.h"

static top_panel_temperature_source_t s_source = TOP_PANEL_TEMPERATURE_RTC_DS3231;

void top_panel_temperature_source_init(void)
{
    s_source = TOP_PANEL_TEMPERATURE_RTC_DS3231;
}

void top_panel_temperature_source_set(top_panel_temperature_source_t source)
{
    if (source == TOP_PANEL_TEMPERATURE_RTC_DS3231 ||
        source == TOP_PANEL_TEMPERATURE_ESP32_S3 ||
        source == TOP_PANEL_TEMPERATURE_DS18B20) {
        s_source = source;
    }
}

top_panel_temperature_source_t top_panel_temperature_source_get(void)
{
    return s_source;
}

const char *top_panel_temperature_source_name(top_panel_temperature_source_t source)
{
    switch (source) {
    case TOP_PANEL_TEMPERATURE_RTC_DS3231:
        return "DS3231";
    case TOP_PANEL_TEMPERATURE_ESP32_S3:
        return "ESP32-S3";
    case TOP_PANEL_TEMPERATURE_DS18B20:
        return "DS18B20";
    default:
        return "Unknown";
    }
}

esp_err_t top_panel_temperature_read(float *out_celsius)
{
    if (out_celsius == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    device_data_snapshot_t snapshot = {0};
    esp_err_t error = device_data_get_snapshot(&snapshot, 0);
    if (error != ESP_OK) {
        return error;
    }

    if (s_source == TOP_PANEL_TEMPERATURE_RTC_DS3231) {
        if (!snapshot.rtc_temperature_valid) {
            return snapshot.rtc_last_error != ESP_OK
                       ? snapshot.rtc_last_error
                       : ESP_ERR_NOT_FOUND;
        }
        *out_celsius = snapshot.rtc_temperature_c;
        return ESP_OK;
    }

    if (s_source == TOP_PANEL_TEMPERATURE_DS18B20) {
        if (!snapshot.ds18b20_temperature_valid) {
            return snapshot.ds18b20_temperature_last_error != ESP_OK
                       ? snapshot.ds18b20_temperature_last_error
                       : ESP_ERR_NOT_FOUND;
        }
        *out_celsius = snapshot.ds18b20_temperature_c;
        return ESP_OK;
    }

    if (!snapshot.mcu_temperature_valid) {
        return snapshot.mcu_temperature_last_error != ESP_OK
                   ? snapshot.mcu_temperature_last_error
                   : ESP_ERR_NOT_FOUND;
    }

    *out_celsius = snapshot.mcu_temperature_c;
    return ESP_OK;
}
