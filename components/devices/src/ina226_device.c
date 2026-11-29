#include "ina226_device.h"

#include <stdint.h>
#include <math.h>
#include "devices_bus.h"
#include "board_config.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_log.h"

#define INA226_REG_CONFIG       0x00
#define INA226_REG_SHUNT        0x01
#define INA226_REG_BUS          0x02
#define INA226_REG_POWER        0x03
#define INA226_REG_CURRENT      0x04
#define INA226_REG_CALIBRATION  0x05
#define INA226_REG_MASK_ENABLE  0x06
#define INA226_REG_ALERT_LIMIT  0x07
#define INA226_REG_MANUFACTURER 0xFE
#define INA226_REG_DIE_ID       0xFF

#define INA226_MANUFACTURER_ID  0x5449
#define INA226_CONFIG_DEFAULT   0x04DF /* AVG=16, 588 us, continuous shunt+bus */
#define INA226_SHUNT_LSB_V      0.0000025f
#define INA226_BUS_LSB_V        0.00125f
#define INA226_CALIBRATION_CONST 0.00512f
#define INA226_MAX_SHUNT_V      0.08192f
#define INA226_I2C_TIMEOUT_MS   1000

static const char *TAG = "ina226_device";

struct ina226_device_context {
    i2c_master_dev_handle_t i2c;
    float current_lsb_a;
    float power_lsb_w;
};

static struct ina226_device_context s_sensor;
static bool s_initialized;
static bool s_alert_isr_added;
static ina226_alert_callback_t s_callback;
static void *s_callback_ctx;

static esp_err_t read_register(uint8_t reg, uint16_t *value)
{
    if (!s_sensor.i2c || !value) return ESP_ERR_INVALID_STATE;

    uint8_t bytes[2] = {0};
    esp_err_t err = i2c_master_transmit_receive(
        s_sensor.i2c, &reg, 1, bytes, sizeof(bytes), INA226_I2C_TIMEOUT_MS);
    if (err == ESP_OK) {
        *value = ((uint16_t)bytes[0] << 8) | bytes[1];
    }
    return err;
}

static esp_err_t write_register(uint8_t reg, uint16_t value)
{
    if (!s_sensor.i2c) return ESP_ERR_INVALID_STATE;

    const uint8_t bytes[3] = {
        reg, (uint8_t)(value >> 8), (uint8_t)value
    };
    return i2c_master_transmit(s_sensor.i2c, bytes, sizeof(bytes),
                               INA226_I2C_TIMEOUT_MS);
}

static int32_t round_double_to_i32(double value)
{
    return (int32_t)(value >= 0.0 ? value + 0.5 : value - 0.5);
}

static esp_err_t set_alert_internal(ina226_alert_t alert, float limit,
                                    bool active_high, bool latched)
{
    uint16_t function_bit = 0;
    int32_t raw_limit = 0;

    if (alert != INA226_ALERT_CONVERSION_READY && !isfinite(limit))
        return ESP_ERR_INVALID_ARG;

    switch (alert) {
    case INA226_ALERT_SHUNT_OVER_VOLTAGE:
        function_bit = (1U << 15);
        {
            const double scaled = (double)limit / INA226_SHUNT_LSB_V;
            if (scaled < (double)INT16_MIN - 0.5 ||
                scaled > (double)INT16_MAX + 0.5) return ESP_ERR_INVALID_ARG;
            raw_limit = round_double_to_i32(scaled);
        }
        break;
    case INA226_ALERT_SHUNT_UNDER_VOLTAGE:
        function_bit = (1U << 14);
        {
            const double scaled = (double)limit / INA226_SHUNT_LSB_V;
            if (scaled < (double)INT16_MIN - 0.5 ||
                scaled > (double)INT16_MAX + 0.5) return ESP_ERR_INVALID_ARG;
            raw_limit = round_double_to_i32(scaled);
        }
        break;
    case INA226_ALERT_BUS_OVER_VOLTAGE:
        function_bit = (1U << 13);
        if (limit < 0.0f) return ESP_ERR_INVALID_ARG;
        {
            const double scaled = (double)limit / INA226_BUS_LSB_V;
            if (scaled > (double)UINT16_MAX + 0.5) return ESP_ERR_INVALID_ARG;
            raw_limit = round_double_to_i32(scaled);
        }
        break;
    case INA226_ALERT_BUS_UNDER_VOLTAGE:
        function_bit = (1U << 12);
        if (limit < 0.0f) return ESP_ERR_INVALID_ARG;
        {
            const double scaled = (double)limit / INA226_BUS_LSB_V;
            if (scaled > (double)UINT16_MAX + 0.5) return ESP_ERR_INVALID_ARG;
            raw_limit = round_double_to_i32(scaled);
        }
        break;
    case INA226_ALERT_POWER_OVER_LIMIT:
        function_bit = (1U << 11);
        if (limit < 0.0f || s_sensor.power_lsb_w <= 0.0f)
            return ESP_ERR_INVALID_ARG;
        {
            const double scaled = (double)limit / s_sensor.power_lsb_w;
            if (scaled > (double)UINT16_MAX + 0.5) return ESP_ERR_INVALID_ARG;
            raw_limit = round_double_to_i32(scaled);
        }
        break;
    case INA226_ALERT_CONVERSION_READY:
        function_bit = (1U << 10);
        raw_limit = 0;
        break;
    default:
        return ESP_ERR_INVALID_ARG;
    }

    uint16_t mask = function_bit;
    if (active_high) mask |= (1U << 1); /* APOL */
    if (latched) mask |= (1U << 0);     /* LEN */

    esp_err_t err = ESP_OK;
    if (alert != INA226_ALERT_CONVERSION_READY) {
        err = write_register(INA226_REG_ALERT_LIMIT, (uint16_t)raw_limit);
    }
    if (err == ESP_OK) {
        err = write_register(INA226_REG_MASK_ENABLE, mask);
    }
    return err;
}

static void IRAM_ATTR alert_isr(void *arg)
{
    (void)arg;
    if (s_callback) {
        s_callback(s_callback_ctx);
    }
}

static void cleanup_sensor(void)
{
    if (s_alert_isr_added && BOARD_INA_ALR != BOARD_PIN_NC) {
        (void)gpio_isr_handler_remove(BOARD_INA_ALR);
        s_alert_isr_added = false;
    }
    s_callback = NULL;
    s_callback_ctx = NULL;

    if (s_sensor.i2c) {
        (void)write_register(INA226_REG_MASK_ENABLE, 0);
        (void)i2c_master_bus_rm_device(s_sensor.i2c);
        s_sensor.i2c = NULL;
    }
    s_sensor.current_lsb_a = 0.0f;
    s_sensor.power_lsb_w = 0.0f;
    s_initialized = false;
}

esp_err_t ina226_device_init(const ina226_device_config_t *config)
{
    if (!config || !isfinite(config->shunt_resistance_ohms) ||
        !isfinite(config->maximum_current_amps) ||
        config->shunt_resistance_ohms <= 0.0f ||
        config->maximum_current_amps <= 0.0f) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_initialized) return ESP_ERR_INVALID_STATE;
    if (config->configure_alert && BOARD_INA_ALR == BOARD_PIN_NC)
        return ESP_ERR_INVALID_STATE;

    const uint8_t address = config->address ? config->address : INA226_I2C_ADDRESS_DEFAULT;
    if (address < 0x40 || address > 0x4F) return ESP_ERR_INVALID_ARG;

    const float maximum_shunt_voltage =
        config->maximum_current_amps * config->shunt_resistance_ohms;
    if (maximum_shunt_voltage > INA226_MAX_SHUNT_V) {
        ESP_LOGE(TAG, "Configured current range would exceed INA226 +/-81.92 mV shunt range");
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = devices_i2c_init();
    if (err != ESP_OK) return err;

    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = 100000,
    };
    err = i2c_master_bus_add_device(devices_i2c_get_handle(), &dev_cfg,
                                    &s_sensor.i2c);
    if (err != ESP_OK) {
        s_sensor.i2c = NULL;
        return err;
    }

    /* Read the manufacturer ID as a connectivity probe. Compatible clones
     * are allowed, but an unexpected ID is reported for diagnostics. */
    uint16_t manufacturer = 0;
    err = read_register(INA226_REG_MANUFACTURER, &manufacturer);
    if (err != ESP_OK) {
        cleanup_sensor();
        return err;
    }
    if (manufacturer != INA226_MANUFACTURER_ID) {
        ESP_LOGW(TAG, "Unexpected manufacturer ID 0x%04X (expected 0x%04X)",
                 manufacturer, INA226_MANUFACTURER_ID);
    }

    const float current_lsb = config->maximum_current_amps / 32768.0f;
    const double calibration_f =
        (double)INA226_CALIBRATION_CONST /
        ((double)current_lsb * config->shunt_resistance_ohms);
    if (calibration_f < 1.0f || calibration_f > 65535.0f) {
        cleanup_sensor();
        return ESP_ERR_INVALID_ARG;
    }
    const uint16_t calibration = (uint16_t)(calibration_f + 0.5f);

    s_sensor.current_lsb_a = current_lsb;
    s_sensor.power_lsb_w = 25.0f * current_lsb;

    err = write_register(INA226_REG_CALIBRATION, calibration);
    if (err == ESP_OK) {
        err = write_register(INA226_REG_CONFIG, INA226_CONFIG_DEFAULT);
    }
    if (err != ESP_OK) {
        cleanup_sensor();
        return err;
    }

    if (config->configure_alert) {
        err = set_alert_internal(config->alert, config->alert_limit, false, false);
        if (err != ESP_OK) {
            cleanup_sensor();
            return err;
        }

        const gpio_config_t pin_cfg = {
            .pin_bit_mask = 1ULL << BOARD_INA_ALR,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_NEGEDGE,
        };
        err = gpio_config(&pin_cfg);
        if (err != ESP_OK) {
            cleanup_sensor();
            return err;
        }

        s_callback = config->alert_callback;
        s_callback_ctx = config->alert_user_ctx;
        esp_err_t isr_err = gpio_install_isr_service(0);
        if (isr_err != ESP_OK && isr_err != ESP_ERR_INVALID_STATE) {
            cleanup_sensor();
            return isr_err;
        }
        err = gpio_isr_handler_add(BOARD_INA_ALR, alert_isr, NULL);
        if (err != ESP_OK) {
            cleanup_sensor();
            return err;
        }
        s_alert_isr_added = true;
    }

    s_initialized = true;
    ESP_LOGI(TAG, "INA226 initialized at 0x%02X (shunt %.6f ohm, current LSB %.3f uA)",
             (unsigned)dev_cfg.device_address, config->shunt_resistance_ohms,
             current_lsb * 1000000.0f);
    return ESP_OK;
}

esp_err_t ina226_device_deinit(void)
{
    if (!s_sensor.i2c) {
        s_initialized = false;
        return ESP_OK;
    }
    cleanup_sensor();
    return ESP_OK;
}

esp_err_t ina226_device_read(ina226_measurements_t *out)
{
    if (!s_initialized || !out) return ESP_ERR_INVALID_STATE;

    uint16_t raw_shunt = 0;
    uint16_t raw_bus = 0;
    uint16_t raw_current = 0;
    uint16_t raw_power = 0;

    esp_err_t err = read_register(INA226_REG_SHUNT, &raw_shunt);
    if (err == ESP_OK) err = read_register(INA226_REG_BUS, &raw_bus);
    if (err == ESP_OK) err = read_register(INA226_REG_CURRENT, &raw_current);
    if (err == ESP_OK) err = read_register(INA226_REG_POWER, &raw_power);
    if (err != ESP_OK) return err;

    const ina226_measurements_t result = {
        .bus_voltage_v = (float)raw_bus * INA226_BUS_LSB_V,
        .shunt_voltage_v = (float)(int16_t)raw_shunt * INA226_SHUNT_LSB_V,
        .current_a = (float)(int16_t)raw_current * s_sensor.current_lsb_a,
        .power_w = (float)raw_power * s_sensor.power_lsb_w,
    };
    *out = result;
    return ESP_OK;
}

esp_err_t ina226_device_set_alert(ina226_alert_t alert, float limit,
                                  bool active_high, bool latched)
{
    if (!s_initialized) return ESP_ERR_INVALID_STATE;
    esp_err_t err = set_alert_internal(alert, limit, active_high, latched);
    if (err == ESP_OK && s_alert_isr_added) {
        err = gpio_set_intr_type(BOARD_INA_ALR,
                                 active_high ? GPIO_INTR_POSEDGE : GPIO_INTR_NEGEDGE);
    }
    return err;
}

ina226_handle_t ina226_device_get_handle(void)
{
    return s_initialized ? &s_sensor : NULL;
}
