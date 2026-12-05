#include "ds18b20_test.h"

#include "board_config.h"
#include "device_data.h"
#include "ds18b20.h"
#include "esp_log.h"
#include "onewire_bus.h"
#include "terminal_test_common.h"

static const char *TAG = "test_ds18b20";

static onewire_bus_handle_t s_bus;
static ds18b20_device_handle_t s_sensor;
static bool s_started;

esp_err_t ds18b20_test_start(void)
{
    esp_err_t error = terminal_test_lock_take();
    if (error != ESP_OK) {
        return error;
    }

    if (s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    if (s_bus == NULL) {
        const onewire_bus_config_t bus_config = {
            .bus_gpio_num = BOARD_DALLAS_SENSE,
            .flags = {
                .en_pull_up = true,
            },
        };
        const onewire_bus_rmt_config_t rmt_config = {
            .max_rx_bytes = 10,
        };

        error = onewire_new_bus_rmt(&bus_config, &rmt_config, &s_bus);
        if (error != ESP_OK) {
            s_bus = NULL;
            ESP_LOGE(TAG, "1-Wire bus initialization failed on GPIO%d: %s",
                     (int)BOARD_DALLAS_SENSE, esp_err_to_name(error));
            terminal_test_lock_give();
            return error;
        }
        ESP_LOGI(TAG, "1-Wire RMT bus initialized on GPIO%d",
                 (int)BOARD_DALLAS_SENSE);
    }

    if (s_sensor == NULL) {
        const ds18b20_config_t sensor_config = {};
        error = ds18b20_new_device_from_bus(
            s_bus, &sensor_config, &s_sensor);
        if (error != ESP_OK) {
            s_sensor = NULL;
            ESP_LOGE(TAG, "No DS18B20 detected: %s", esp_err_to_name(error));
            terminal_test_lock_give();
            return error;
        }
    }

    /* Match the application monitor's 10-bit setting and conversion timing. */
    error = ds18b20_set_resolution(s_sensor, DS18B20_RESOLUTION_10B);
    if (error != ESP_OK) {
        (void)ds18b20_del_device(s_sensor);
        s_sensor = NULL;
        ESP_LOGE(TAG, "Could not configure DS18B20 resolution: %s",
                 esp_err_to_name(error));
        terminal_test_lock_give();
        return error;
    }

    s_started = true;
    ESP_LOGI(TAG, "DS18B20 initialized on GPIO%d (10-bit resolution)",
             (int)BOARD_DALLAS_SENSE);
    terminal_test_lock_give();
    return ESP_OK;
}

esp_err_t ds18b20_test_poll(void)
{
    esp_err_t error = terminal_test_lock_take();
    if (error != ESP_OK) {
        return error;
    }
    if (!s_started || s_sensor == NULL) {
        terminal_test_lock_give();
        return ESP_ERR_INVALID_STATE;
    }

    float temperature_c = 0.0f;
    error = ds18b20_trigger_temperature_conversion(s_sensor);
    if (error == ESP_OK) {
        error = ds18b20_get_temperature(s_sensor, &temperature_c);
    }

    if (error == ESP_OK) {
        ESP_LOGI(TAG, "Temperature %.2f C", temperature_c);
    } else {
        ESP_LOGW(TAG, "DS18B20 temperature read failed: %s",
                 esp_err_to_name(error));
    }

    device_data_snapshot_t snapshot = {0};
    const esp_err_t snapshot_error = terminal_test_snapshot_load(&snapshot);
    if (snapshot_error == ESP_OK) {
        snapshot.ds18b20_temperature_valid = (error == ESP_OK);
        snapshot.ds18b20_temperature_last_error = error;
        if (error == ESP_OK) {
            snapshot.ds18b20_temperature_c = temperature_c;
        }
        const esp_err_t publish_error = terminal_test_snapshot_publish(&snapshot);
        if (publish_error != ESP_OK) {
            ESP_LOGD(TAG, "Could not publish DS18B20 snapshot: %s",
                     esp_err_to_name(publish_error));
        }
    } else {
        ESP_LOGD(TAG, "Could not read shared device snapshot: %s",
                 esp_err_to_name(snapshot_error));
    }

    terminal_test_lock_give();
    return error;
}

esp_err_t ds18b20_test_stop(void)
{
    esp_err_t error = terminal_test_lock_take();
    if (error != ESP_OK) {
        return error;
    }
    if (!s_started && s_sensor == NULL && s_bus == NULL) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    if (s_sensor != NULL) {
        error = ds18b20_del_device(s_sensor);
        if (error != ESP_OK) {
            ESP_LOGE(TAG, "DS18B20 deinitialization failed: %s",
                     esp_err_to_name(error));
            terminal_test_lock_give();
            return error;
        }
        s_sensor = NULL;
    }
    s_started = false;

    if (s_bus != NULL) {
        error = onewire_bus_del(s_bus);
        if (error != ESP_OK) {
            ESP_LOGE(TAG, "1-Wire bus deinitialization failed: %s",
                     esp_err_to_name(error));
            terminal_test_lock_give();
            return error;
        }
        s_bus = NULL;
    }

    s_started = false;
    ESP_LOGI(TAG, "DS18B20 test stopped");
    terminal_test_lock_give();
    return ESP_OK;
}

bool ds18b20_test_is_started(void)
{
    if (terminal_test_lock_take() != ESP_OK) {
        return false;
    }
    const bool started = s_started;
    terminal_test_lock_give();
    return started;
}
