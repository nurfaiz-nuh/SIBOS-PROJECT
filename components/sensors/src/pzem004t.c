#include "pzem004t.h"
#include "pzem_common.h"
#include "board_config.h"
#include "driver/uart.h"

static pzem004t_config_t s_cfg;
static bool s_ready;

pzem004t_config_t pzem004t_default_config(void)
{
    return (pzem004t_config_t) {
        .uart_port = UART_NUM_1,
        .tx_gpio = BOARD_UART_TX2,
        .rx_gpio = BOARD_UART_RX2,
        .address = 0xF8,
        .baud_rate = 9600,
        .response_timeout_ms = 250,
    };
}

esp_err_t pzem004t_init(const pzem004t_config_t *config)
{
    if (!config || config->tx_gpio < 0 || config->rx_gpio < 0 ||
        config->uart_port < UART_NUM_0 || config->uart_port >= UART_NUM_MAX ||
        config->address == 0) return ESP_ERR_INVALID_ARG;

/*
 * ESP-IDF v6 exposes USB Serial/JTAG's pin ownership through the peripheral
 * enable symbol as well as the console-selection symbol. Keep GPIO19/20
 * unavailable whenever either configuration enables that interface.
 */
#if (defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED) && CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED) || \
    (defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG) && CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG)
    if (config->tx_gpio == 19 || config->tx_gpio == 20 ||
        config->rx_gpio == 19 || config->rx_gpio == 20)
        return ESP_ERR_INVALID_STATE;
#endif
    if (s_ready) return ESP_ERR_INVALID_STATE;
    s_cfg = *config;
    uart_config_t uart_cfg = {
        .baud_rate = s_cfg.baud_rate,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_driver_install(s_cfg.uart_port, 512, 0, 0, NULL, 0);
    if (err != ESP_OK) return err;
    err = uart_param_config(s_cfg.uart_port, &uart_cfg);
    if (err == ESP_OK)
        err = uart_set_pin(s_cfg.uart_port, s_cfg.tx_gpio, s_cfg.rx_gpio,
                           UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) { uart_driver_delete(s_cfg.uart_port); return err; }
    s_ready = true;
    return ESP_OK;
}

esp_err_t pzem004t_deinit(void)
{
    if (!s_ready) return ESP_OK;
    esp_err_t err = uart_driver_delete(s_cfg.uart_port);
    if (err == ESP_OK) s_ready = false;
    return err;
}

esp_err_t pzem004t_read_ex(pzem004t_measurements_t *out, bool *device_responded)
{
    if (device_responded != NULL) *device_responded = false;
    if (!s_ready || !out) return ESP_ERR_INVALID_STATE;
    uint16_t r[10];
    esp_err_t err = pzem_modbus_read_input(s_cfg.uart_port, s_cfg.address, 0, 10,
                                           r, device_responded,
                                           s_cfg.response_timeout_ms);
    if (err != ESP_OK) return err;
    out->voltage_v = r[0] * 0.1f;
    out->current_a = (((uint32_t)r[2] << 16) | r[1]) * 0.001f;
    out->active_power_w = (((uint32_t)r[4] << 16) | r[3]) * 0.1f;
    out->energy_wh = ((uint32_t)r[6] << 16) | r[5];
    out->frequency_hz = r[7] * 0.1f;
    out->power_factor = r[8] * 0.01f;
    out->alarm = (r[9] == 0xFFFF);
    return ESP_OK;
}

esp_err_t pzem004t_read(pzem004t_measurements_t *out)
{
    return pzem004t_read_ex(out, NULL);
}

esp_err_t pzem004t_reset_energy(void)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    uint8_t frame[4] = { s_cfg.address, 0x42, 0, 0 };
    uint16_t crc = pzem_modbus_crc16(frame, 2);
    frame[2] = crc & 0xFF; frame[3] = crc >> 8;
    uart_flush_input(s_cfg.uart_port);
    if (uart_write_bytes(s_cfg.uart_port, frame, sizeof(frame)) != sizeof(frame))
        return ESP_FAIL;
    return uart_wait_tx_done(s_cfg.uart_port, pdMS_TO_TICKS(s_cfg.response_timeout_ms));
}
