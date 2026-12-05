#include "pzem017.h"
#include "pzem_common.h"
#include "board_config.h"
#include "driver/uart.h"

static pzem017_config_t s_cfg;
static bool s_ready;

pzem017_config_t pzem017_default_config(void)
{
    return (pzem017_config_t) {
        .uart_port = UART_NUM_2,
        .tx_gpio = BOARD_UART_TX1,
        .rx_gpio = BOARD_UART_RX1,
        .direction_mode = PZEM017_DIRECTION_AUTO,
        .rts_gpio = BOARD_UART_RTS,
        .address = 0x01,
        .baud_rate = 9600,
        .stop_bits = UART_STOP_BITS_1,
        .response_timeout_ms = 250,
    };
}

esp_err_t pzem017_init(const pzem017_config_t *config)
{
    if (!config || config->tx_gpio < 0 || config->rx_gpio < 0 ||
        config->uart_port < UART_NUM_0 || config->uart_port >= UART_NUM_MAX ||
        config->address == 0 ||
        (config->direction_mode != PZEM017_DIRECTION_AUTO &&
         config->direction_mode != PZEM017_DIRECTION_MANUAL_RTS))
        return ESP_ERR_INVALID_ARG;

    if (config->direction_mode == PZEM017_DIRECTION_MANUAL_RTS &&
        config->rts_gpio < 0)
        return ESP_ERR_INVALID_ARG;
    if (s_ready) return ESP_ERR_INVALID_STATE;

    s_cfg = *config;
    uart_config_t uart_cfg = {
        .baud_rate = s_cfg.baud_rate,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = s_cfg.stop_bits,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    esp_err_t err = uart_driver_install(s_cfg.uart_port, 512, 0, 0, NULL, 0);
    if (err != ESP_OK) return err;

    err = uart_param_config(s_cfg.uart_port, &uart_cfg);
    if (err == ESP_OK) {
        int rts = (s_cfg.direction_mode == PZEM017_DIRECTION_MANUAL_RTS)
                      ? s_cfg.rts_gpio
                      : UART_PIN_NO_CHANGE;
        err = uart_set_pin(s_cfg.uart_port, s_cfg.tx_gpio, s_cfg.rx_gpio,
                           rts, UART_PIN_NO_CHANGE);
    }
    if (err == ESP_OK && s_cfg.direction_mode == PZEM017_DIRECTION_MANUAL_RTS)
        err = uart_set_mode(s_cfg.uart_port, UART_MODE_RS485_HALF_DUPLEX);

    if (err != ESP_OK) {
        uart_driver_delete(s_cfg.uart_port);
        return err;
    }

    s_ready = true;
    return ESP_OK;
}

esp_err_t pzem017_deinit(void)
{
    if (!s_ready) return ESP_OK;
    esp_err_t err = uart_driver_delete(s_cfg.uart_port);
    if (err == ESP_OK) s_ready = false;
    return err;
}

esp_err_t pzem017_read_ex(pzem017_measurements_t *out, bool *device_responded)
{
    if (device_responded != NULL) *device_responded = false;
    if (!s_ready || !out) return ESP_ERR_INVALID_STATE;
    uint16_t r[8];
    esp_err_t err = pzem_modbus_read_input(s_cfg.uart_port, s_cfg.address, 0, 8,
                                           r, device_responded,
                                           s_cfg.response_timeout_ms);
    if (err != ESP_OK) return err;
    out->voltage_v = r[0] * 0.01f;
    out->current_a = r[1] * 0.01f;
    out->power_w = (((uint32_t)r[3] << 16) | r[2]) * 0.1f;
    out->energy_wh = ((uint32_t)r[5] << 16) | r[4];
    out->high_voltage_alarm = r[6] == 0xFFFF;
    out->low_voltage_alarm = r[7] == 0xFFFF;
    return ESP_OK;
}

esp_err_t pzem017_read(pzem017_measurements_t *out)
{
    return pzem017_read_ex(out, NULL);
}
