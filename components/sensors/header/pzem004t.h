#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "driver/uart.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float voltage_v, current_a, active_power_w, frequency_hz, power_factor;
    uint32_t energy_wh;
    bool alarm;
} pzem004t_measurements_t;

typedef struct {
    uart_port_t uart_port;
    int tx_gpio;
    int rx_gpio;
    uint8_t address;       /* V3.0 single-device default: 0xF8 */
    uint32_t baud_rate;    /* Default: 9600 */
    uint32_t response_timeout_ms;
} pzem004t_config_t;

pzem004t_config_t pzem004t_default_config(void);
esp_err_t pzem004t_init(const pzem004t_config_t *config);
esp_err_t pzem004t_deinit(void);
esp_err_t pzem004t_read(pzem004t_measurements_t *out);
/** Read measurements and optionally report a CRC-valid response from the configured slave. */
esp_err_t pzem004t_read_ex(pzem004t_measurements_t *out, bool *device_responded);
esp_err_t pzem004t_reset_energy(void);

#ifdef __cplusplus
}
#endif
