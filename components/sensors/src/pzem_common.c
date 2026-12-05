#include "pzem_common.h"
#include <stdbool.h>
#include <string.h>
#include "freertos/FreeRTOS.h"

#define MODBUS_MAX_REGISTERS 16
#define MODBUS_FRAME_MAX (5 + 2 * MODBUS_MAX_REGISTERS)

uint16_t pzem_modbus_crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
    }
    return crc;
}

static esp_err_t read_exact(uart_port_t port, uint8_t *dst, size_t length,
                            uint32_t timeout_ms)
{
    size_t received = 0;
    while (received < length) {
        int n = uart_read_bytes(port, dst + received, length - received,
                                pdMS_TO_TICKS(timeout_ms));
        if (n <= 0) return ESP_ERR_TIMEOUT;
        received += (size_t)n;
    }
    return ESP_OK;
}

static esp_err_t send_request(uart_port_t port, const uint8_t *request,
                              size_t length, uint32_t timeout_ms)
{
    uart_flush_input(port);
    int written = uart_write_bytes(port, request, length);
    if (written != (int)length) return ESP_FAIL;
    return uart_wait_tx_done(port, pdMS_TO_TICKS(timeout_ms));
}

static bool crc_valid(const uint8_t *frame, size_t length)
{
    uint16_t crc = pzem_modbus_crc16(frame, length - 2);
    return frame[length - 2] == (uint8_t)crc &&
           frame[length - 1] == (uint8_t)(crc >> 8);
}

esp_err_t pzem_modbus_read_input(uart_port_t port, uint8_t address,
                                 uint16_t first_register, uint16_t count,
                                 uint16_t *registers, bool *device_responded,
                                 uint32_t timeout_ms)
{
    if (device_responded != NULL) *device_responded = false;
    if (!registers || count == 0 || count > MODBUS_MAX_REGISTERS || address == 0)
        return ESP_ERR_INVALID_ARG;

    uint8_t request[8] = { address, 0x04, first_register >> 8, first_register,
                           count >> 8, count, 0, 0 };
    uint16_t crc = pzem_modbus_crc16(request, 6);
    request[6] = crc & 0xFF;
    request[7] = crc >> 8;
    esp_err_t err = send_request(port, request, sizeof(request), timeout_ms);
    if (err != ESP_OK) return err;

    uint8_t response[MODBUS_FRAME_MAX] = {0};
    err = read_exact(port, response, 3, timeout_ms);
    if (err != ESP_OK) return err;
    size_t expected = (response[1] & 0x80) ? 5 : 5 + response[2];
    if (expected > sizeof(response) || expected < 5) return ESP_ERR_INVALID_RESPONSE;
    err = read_exact(port, response + 3, expected - 3, timeout_ms);
    if (err != ESP_OK) return err;
    if (response[0] != address) return ESP_ERR_INVALID_RESPONSE;
    if (!crc_valid(response, expected)) return ESP_ERR_INVALID_CRC;

    /*
     * A matching slave address and valid Modbus CRC prove that the expected
     * meter replied, even when it returned an exception or unusable payload.
     * Keep this independent from the measurement-read result.
     */
    if (device_responded != NULL) *device_responded = true;

    if (response[1] & 0x80) return ESP_FAIL;
    if (response[1] != 0x04 || response[2] != 2 * count)
        return ESP_ERR_INVALID_RESPONSE;

    for (uint16_t i = 0; i < count; ++i)
        registers[i] = ((uint16_t)response[3 + 2*i] << 8) | response[4 + 2*i];
    return ESP_OK;
}

esp_err_t pzem_modbus_write_single(uart_port_t port, uint8_t address,
                                   uint16_t reg, uint16_t value, uint32_t timeout_ms)
{
    uint8_t request[8] = { address, 0x06, reg >> 8, reg, value >> 8, value, 0, 0 };
    uint16_t crc = pzem_modbus_crc16(request, 6);
    request[6] = crc & 0xFF;
    request[7] = crc >> 8;
    esp_err_t err = send_request(port, request, sizeof(request), timeout_ms);
    if (err != ESP_OK) return err;

    uint8_t response[8] = {0};
    err = read_exact(port, response, 2, timeout_ms);
    if (err != ESP_OK) return err;
    size_t expected = (response[1] & 0x80) ? 5 : 8;
    err = read_exact(port, response + 2, expected - 2, timeout_ms);
    if (err != ESP_OK) return err;
    if (!crc_valid(response, expected)) return ESP_ERR_INVALID_CRC;
    if (response[0] != address || (response[1] & 0x80)) return ESP_FAIL;
    if (expected != 8 || memcmp(request, response, 6) != 0)
        return ESP_ERR_INVALID_RESPONSE;
    return ESP_OK;
}
