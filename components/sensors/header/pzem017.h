#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "driver/uart.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float voltage_v, current_a, power_w;
    uint32_t energy_wh;
    bool high_voltage_alarm, low_voltage_alarm;
} pzem017_measurements_t;

typedef enum {
    PZEM017_DIRECTION_AUTO = 0,       /* Four-pin auto-direction TTL/RS485 adapter */
    PZEM017_DIRECTION_MANUAL_RTS,    /* DE and /RE tied to the UART RTS pin */
} pzem017_direction_mode_t;

typedef struct {
    uart_port_t uart_port;
    int tx_gpio;
    int rx_gpio;
    pzem017_direction_mode_t direction_mode;
    int rts_gpio;          /* Used only for PZEM017_DIRECTION_MANUAL_RTS */
    uint8_t address;       /* Common factory default: 0x01 */
    uint32_t baud_rate;    /* Default: 9600 */
    uart_stop_bits_t stop_bits; /* Default 1; configure per exact meter revision */
    uint32_t response_timeout_ms;
} pzem017_config_t;

pzem017_config_t pzem017_default_config(void);
esp_err_t pzem017_init(const pzem017_config_t *config);
esp_err_t pzem017_deinit(void);
esp_err_t pzem017_read(pzem017_measurements_t *out);
/** Read measurements and optionally report a CRC-valid response from the configured slave. */
esp_err_t pzem017_read_ex(pzem017_measurements_t *out, bool *device_responded);

#ifdef __cplusplus
}
#endif
