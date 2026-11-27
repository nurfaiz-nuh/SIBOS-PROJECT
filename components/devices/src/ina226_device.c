#include "ina226_device.h"
#include "devices_bus.h"
#include "main.h"
#include "driver/gpio.h"
#include "esp_log.h"

static const char *TAG = "ina226_device";
static ina226_handle_t s_sensor;
static ina226_alert_callback_t s_callback;
static void *s_callback_ctx;

static void IRAM_ATTR alert_isr(void *arg)
{
    (void)arg;
    if (s_callback) s_callback(s_callback_ctx);
}

esp_err_t ina226_device_init(const ina226_device_config_t *config)
{
    if (!config || config->shunt_resistance_ohms <= 0.0f ||
        config->maximum_current_amps <= 0.0f) return ESP_ERR_INVALID_ARG;
    if (s_sensor) return ESP_ERR_INVALID_STATE;
    if (BOARD_INA_ALR == BOARD_PIN_NC) return ESP_ERR_INVALID_STATE;

    esp_err_t err = devices_i2c_init();
    if (err != ESP_OK) return err;

    ina226_config_t cfg = ina226_get_default_config();
    cfg.i2c_address = config->address ? config->address : INA226_I2C_ADDRESS_DEFAULT;
    cfg.shunt_resistance_ohms = config->shunt_resistance_ohms;
    cfg.maximum_current_amps = config->maximum_current_amps;
    err = ina226_create(devices_i2c_get_handle(), &cfg, &s_sensor);
    if (err != ESP_OK) return err;

    if (config->configure_alert) {
        err = ina226_set_alert(s_sensor, config->alert, config->alert_limit, false, false);
        if (err != ESP_OK) { ina226_delete(s_sensor); s_sensor = NULL; return err; }
        gpio_config_t pin_cfg = {
            .pin_bit_mask = 1ULL << BOARD_INA_ALR,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_NEGEDGE,
        };
        err = gpio_config(&pin_cfg);
        if (err != ESP_OK) { ina226_delete(s_sensor); s_sensor = NULL; return err; }
        s_callback = config->alert_callback;
        s_callback_ctx = config->alert_user_ctx;
        esp_err_t isr_err = gpio_install_isr_service(0);
        if (isr_err != ESP_OK && isr_err != ESP_ERR_INVALID_STATE) {
            ina226_delete(s_sensor); s_sensor = NULL; return isr_err;
        }
        err = gpio_isr_handler_add(BOARD_INA_ALR, alert_isr, NULL);
        if (err != ESP_OK) { ina226_delete(s_sensor); s_sensor = NULL; return err; }
    }
    ESP_LOGI(TAG, "INA226 initialized at 0x%02X", cfg.i2c_address);
    return ESP_OK;
}

esp_err_t ina226_device_deinit(void)
{
    if (!s_sensor) return ESP_OK;
    if (BOARD_INA_ALR != BOARD_PIN_NC) gpio_isr_handler_remove(BOARD_INA_ALR);
    s_callback = NULL;
    esp_err_t err = ina226_delete(s_sensor);
    if (err == ESP_OK) s_sensor = NULL;
    return err;
}

esp_err_t ina226_device_read(ina226_measurements_t *out)
{
    if (!s_sensor || !out) return ESP_ERR_INVALID_STATE;
    return ina226_read_measurements(s_sensor, out);
}

esp_err_t ina226_device_set_alert(ina226_alert_t alert, float limit, bool active_high, bool latched)
{
    if (!s_sensor) return ESP_ERR_INVALID_STATE;
    return ina226_set_alert(s_sensor, alert, limit, active_high, latched);
}

ina226_handle_t ina226_device_get_handle(void) { return s_sensor; }
