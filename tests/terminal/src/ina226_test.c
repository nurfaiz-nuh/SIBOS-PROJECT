#include "ina226_test.h"

#include "project_config.h"
#include "ina226_device.h"
#include "terminal_test_common.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "test_ina226";
static bool s_started;

esp_err_t ina226_test_start(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;

    if (s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    const ina226_device_config_t config = {
        .address = 0x40,
        .shunt_resistance_ohms = (float)SIBOS_CFG_DEVICES_INA226_SHUNT_MILLIOHMS / 1000.0f,
        .maximum_current_amps = (float)SIBOS_CFG_DEVICES_INA226_MAX_CURRENT_MA / 1000.0f,
    };

    err = ina226_device_init(&config);
    if (err == ESP_OK) {
        s_started = true;
        ESP_LOGI(TAG, "INA226 initialized (I2C address 0x%02X, shunt %.3f ohm)",
                 config.address, config.shunt_resistance_ohms);
    } else {
        ESP_LOGE(TAG, "INA226 initialization failed: %s", esp_err_to_name(err));
    }

    terminal_test_lock_give();
    return err;
}

esp_err_t ina226_test_poll(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (!s_started) {
        terminal_test_lock_give();
        return ESP_ERR_INVALID_STATE;
    }

    ina226_measurements_t m = {0};
    err = ina226_device_read(&m);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Bus %.3f V | Shunt %.3f mV | Current %.3f A | Power %.3f W",
                 m.bus_voltage_v, m.shunt_voltage_v * 1000.0f,
                 m.current_a, m.power_w);
    } else {
        ESP_LOGW(TAG, "INA226 read failed: %s", esp_err_to_name(err));
    }

    device_data_snapshot_t snapshot;
    if (terminal_test_snapshot_load(&snapshot) == ESP_OK) {
        snapshot.ina226_valid = (err == ESP_OK);
        snapshot.ina226_last_error = err;
        snapshot.ina226_status = (err == ESP_OK)
                                     ? DEVICE_STATUS_READY
                                     : DEVICE_STATUS_RECOVERING;
        if (err == ESP_OK) {
            snapshot.ina226 = (device_ina226_measurements_t) {
                .bus_voltage_v = m.bus_voltage_v,
                .shunt_voltage_v = m.shunt_voltage_v,
                .current_a = m.current_a,
                .power_w = m.power_w,
            };
            snapshot.ina226_last_success_us = esp_timer_get_time();
            snapshot.ina226_consecutive_failures = 0;
        } else {
            snapshot.ina226_consecutive_failures++;
        }
        esp_err_t publish_err = terminal_test_snapshot_publish(&snapshot);
        if (publish_err != ESP_OK) {
            ESP_LOGD(TAG, "Could not publish INA226 snapshot: %s",
                     esp_err_to_name(publish_err));
        }
    }

    terminal_test_lock_give();
    return err;
}

esp_err_t ina226_test_stop(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (!s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    err = ina226_device_deinit();
    if (err == ESP_OK) {
        s_started = false;
        ESP_LOGI(TAG, "INA226 stopped");
    }
    terminal_test_lock_give();
    return err;
}

bool ina226_test_is_started(void)
{
    if (terminal_test_lock_take() != ESP_OK) return false;
    bool started = s_started;
    terminal_test_lock_give();
    return started;
}
