#pragma once
#include <stddef.h>
#include <stdint.h>
#include "driver/uart.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

uint16_t pzem_modbus_crc16(const uint8_t *data, size_t length);
esp_err_t pzem_modbus_read_input(uart_port_t port, uint8_t address,
                                 uint16_t first_register, uint16_t count,
                                 uint16_t *registers, uint32_t timeout_ms);
esp_err_t pzem_modbus_write_single(uart_port_t port, uint8_t address,
                                   uint16_t reg, uint16_t value,
                                   uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
