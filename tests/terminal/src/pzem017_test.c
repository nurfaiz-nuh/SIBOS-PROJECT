#include "pzem017_test.h"

#include "pzem017.h"
#include "terminal_test_common.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "test_pzem017";
static bool s_started;

esp_err_t pzem017_test_start(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    pzem017_config_t config = pzem017_default_config();
    err = pzem017_init(&config);
    if (err == ESP_OK) {
        s_started = true;
        ESP_LOGI(TAG,
                 "PZEM-017 UART%u initialized (TX=%d RX=%d, %lu baud, addr 0x%02X, %s direction)",
                 (unsigned)config.uart_port, config.tx_gpio, config.rx_gpio,
                 (unsigned long)config.baud_rate, config.address,
                 config.direction_mode == PZEM017_DIRECTION_AUTO ? "automatic" : "manual RTS");
    } else {
        ESP_LOGE(TAG, "PZEM-017 initialization failed: %s", esp_err_to_name(err));
    }

    terminal_test_lock_give();
    return err;
}

esp_err_t pzem017_test_poll(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (!s_started) {
        terminal_test_lock_give();
        return ESP_ERR_INVALID_STATE;
    }

    pzem017_measurements_t m = {0};
    bool device_responded = false;
    err = pzem017_read_ex(&m, &device_responded);
    if (err == ESP_OK) {
        ESP_LOGI(TAG,
                 "DC %.2f V | %.2f A | %.1f W | Energy %lu Wh | HV alarm %s | LV alarm %s",
                 m.voltage_v, m.current_a, m.power_w, (unsigned long)m.energy_wh,
                 m.high_voltage_alarm ? "ON" : "off",
                 m.low_voltage_alarm ? "ON" : "off");
    } else if (device_responded) {
        ESP_LOGW(TAG, "PZEM-017 responded, but measurement data is unavailable: %s",
                 esp_err_to_name(err));
    } else {
        ESP_LOGW(TAG, "PZEM-017 did not respond: %s", esp_err_to_name(err));
    }

    device_data_snapshot_t snapshot;
    if (terminal_test_snapshot_load(&snapshot) == ESP_OK) {
        snapshot.pzem017_responding = device_responded;
        snapshot.pzem017_valid = (err == ESP_OK);
        snapshot.pzem017_last_error = err;
        snapshot.pzem017_status = (err == ESP_OK || device_responded)
                                      ? DEVICE_STATUS_READY
                                      : DEVICE_STATUS_RECOVERING;
        if (err == ESP_OK) {
            snapshot.pzem017 = (device_pzem017_measurements_t) {
                .voltage_v = m.voltage_v,
                .current_a = m.current_a,
                .power_w = m.power_w,
                .energy_wh = m.energy_wh,
                .high_voltage_alarm = m.high_voltage_alarm,
                .low_voltage_alarm = m.low_voltage_alarm,
            };
            snapshot.pzem017_last_success_us = esp_timer_get_time();
            snapshot.pzem017_consecutive_failures = 0;
        } else {
            snapshot.pzem017_consecutive_failures++;
        }
        esp_err_t publish_err = terminal_test_snapshot_publish(&snapshot);
        if (publish_err != ESP_OK) {
            ESP_LOGD(TAG, "Could not publish PZEM-017 snapshot: %s",
                     esp_err_to_name(publish_err));
        }
    }

    terminal_test_lock_give();
    return err;
}

esp_err_t pzem017_test_stop(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (!s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    err = pzem017_deinit();
    if (err == ESP_OK) {
        s_started = false;
        ESP_LOGI(TAG, "PZEM-017 stopped");
    }
    terminal_test_lock_give();
    return err;
}

bool pzem017_test_is_started(void)
{
    if (terminal_test_lock_take() != ESP_OK) return false;
    bool started = s_started;
    terminal_test_lock_give();
    return started;
}
