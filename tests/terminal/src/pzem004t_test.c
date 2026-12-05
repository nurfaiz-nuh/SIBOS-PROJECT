#include "pzem004t_test.h"

#include "pzem004t.h"
#include "terminal_test_common.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "test_pzem004t";
static bool s_started;

esp_err_t pzem004t_test_start(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    pzem004t_config_t config = pzem004t_default_config();
    err = pzem004t_init(&config);
    if (err == ESP_OK) {
        s_started = true;
        ESP_LOGI(TAG, "PZEM-004T UART%u initialized (TX=%d RX=%d, %lu baud, addr 0x%02X)",
                 (unsigned)config.uart_port, config.tx_gpio, config.rx_gpio,
                 (unsigned long)config.baud_rate, config.address);
    } else {
        ESP_LOGE(TAG, "PZEM-004T initialization failed: %s", esp_err_to_name(err));
    }

    terminal_test_lock_give();
    return err;
}

esp_err_t pzem004t_test_poll(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (!s_started) {
        terminal_test_lock_give();
        return ESP_ERR_INVALID_STATE;
    }

    pzem004t_measurements_t m = {0};
    bool device_responded = false;
    err = pzem004t_read_ex(&m, &device_responded);
    if (err == ESP_OK) {
        ESP_LOGI(TAG,
                 "AC %.1f V | %.3f A | %.1f W | %.2f Hz | PF %.2f | Energy %lu Wh | Alarm %s",
                 m.voltage_v, m.current_a, m.active_power_w, m.frequency_hz,
                 m.power_factor, (unsigned long)m.energy_wh,
                 m.alarm ? "ON" : "off");
    } else if (device_responded) {
        ESP_LOGW(TAG, "PZEM-004T responded, but measurement data is unavailable: %s",
                 esp_err_to_name(err));
    } else {
        ESP_LOGW(TAG, "PZEM-004T did not respond: %s", esp_err_to_name(err));
    }

    device_data_snapshot_t snapshot;
    if (terminal_test_snapshot_load(&snapshot) == ESP_OK) {
        snapshot.pzem004t_responding = device_responded;
        snapshot.pzem004t_valid = (err == ESP_OK);
        snapshot.pzem004t_last_error = err;
        snapshot.pzem004t_status = (err == ESP_OK || device_responded)
                                       ? DEVICE_STATUS_READY
                                       : DEVICE_STATUS_RECOVERING;
        if (err == ESP_OK) {
            snapshot.pzem004t = (device_pzem004t_measurements_t) {
                .voltage_v = m.voltage_v,
                .current_a = m.current_a,
                .active_power_w = m.active_power_w,
                .energy_wh = m.energy_wh,
                .frequency_hz = m.frequency_hz,
                .power_factor = m.power_factor,
                .alarm = m.alarm,
            };
            snapshot.pzem004t_last_success_us = esp_timer_get_time();
            snapshot.pzem004t_consecutive_failures = 0;
        } else {
            snapshot.pzem004t_consecutive_failures++;
        }
        esp_err_t publish_err = terminal_test_snapshot_publish(&snapshot);
        if (publish_err != ESP_OK) {
            ESP_LOGD(TAG, "Could not publish PZEM-004T snapshot: %s",
                     esp_err_to_name(publish_err));
        }
    }

    terminal_test_lock_give();
    return err;
}

esp_err_t pzem004t_test_stop(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (!s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    err = pzem004t_deinit();
    if (err == ESP_OK) {
        s_started = false;
        ESP_LOGI(TAG, "PZEM-004T stopped");
    }
    terminal_test_lock_give();
    return err;
}

bool pzem004t_test_is_started(void)
{
    if (terminal_test_lock_take() != ESP_OK) return false;
    bool started = s_started;
    terminal_test_lock_give();
    return started;
}
