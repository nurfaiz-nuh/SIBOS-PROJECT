#include "ds3231_device.h"

#include <stdbool.h>
#include <stdint.h>
#include "devices_bus.h"
#include "board_config.h"
#include "driver/gpio.h"
#include "esp_log.h"

#define DS3231_I2C_ADDRESS       0x68
#define DS3231_I2C_TIMEOUT_MS    1000
#define DS3231_REG_TIME          0x00
#define DS3231_REG_CONTROL       0x0E
#define DS3231_REG_STATUS        0x0F
#define DS3231_REG_TEMPERATURE   0x11

#define DS3231_CONTROL_RS2       (1U << 4)
#define DS3231_CONTROL_RS1       (1U << 3)
#define DS3231_CONTROL_INTCN     (1U << 2)
#define DS3231_CONTROL_A2IE      (1U << 1)
#define DS3231_CONTROL_A1IE      (1U << 0)
#define DS3231_STATUS_OSF        (1U << 7)

static const char *TAG = "ds3231_device";

struct ds3231_device_context {
    i2c_master_dev_handle_t i2c;
};

static struct ds3231_device_context s_rtc;
static bool s_initialized;

static esp_err_t read_registers(uint8_t reg, uint8_t *data, size_t length)
{
    if (!s_rtc.i2c || !data || length == 0) return ESP_ERR_INVALID_STATE;
    return i2c_master_transmit_receive(s_rtc.i2c, &reg, 1, data, length,
                                       DS3231_I2C_TIMEOUT_MS);
}

static esp_err_t write_registers(uint8_t reg, const uint8_t *data, size_t length)
{
    if (!s_rtc.i2c || !data || length == 0) return ESP_ERR_INVALID_STATE;
    if (length > 16) return ESP_ERR_INVALID_SIZE;

    uint8_t buffer[17];
    buffer[0] = reg;
    for (size_t i = 0; i < length; ++i) buffer[i + 1] = data[i];
    return i2c_master_transmit(s_rtc.i2c, buffer, length + 1,
                               DS3231_I2C_TIMEOUT_MS);
}

static bool bcd_to_decimal(uint8_t bcd, int *out)
{
    const uint8_t low = bcd & 0x0F;
    const uint8_t high = (bcd >> 4) & 0x0F;
    if (low > 9 || high > 9 || !out) return false;
    *out = (int)high * 10 + low;
    return true;
}

static uint8_t decimal_to_bcd(int value)
{
    return (uint8_t)(((value / 10) << 4) | (value % 10));
}

static bool is_leap_year(int year)
{
    return ((year % 4) == 0 && (year % 100) != 0) || ((year % 400) == 0);
}

static int days_in_month(int year, int month)
{
    static const uint8_t days[] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    if (month < 0 || month > 11) return 0;
    if (month == 1 && is_leap_year(year)) return 29;
    return days[month];
}

static int calculate_yday(int year, int month, int day)
{
    int result = day - 1;
    for (int i = 0; i < month; ++i) result += days_in_month(year, i);
    return result;
}

/* Gregorian weekday, returned using struct tm convention (Sunday = 0). */
static int calculate_wday(int year, int month_one_based, int day)
{
    int y = year;
    int m = month_one_based;
    if (m < 3) {
        --y;
        m += 12;
    }
    const int k = y % 100;
    const int j = y / 100;
    const int h = (day + (13 * (m + 1)) / 5 + k + k / 4 + j / 4 + 5 * j) % 7;
    return (h + 6) % 7;
}

esp_err_t ds3231_device_init(bool enable_1hz_sqw)
{
    if (s_initialized || s_rtc.i2c) return ESP_ERR_INVALID_STATE;

    esp_err_t err = devices_i2c_init();
    if (err != ESP_OK) return err;

    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DS3231_I2C_ADDRESS,
        .scl_speed_hz = 100000,
    };
    err = i2c_master_bus_add_device(devices_i2c_get_handle(), &dev_cfg,
                                    &s_rtc.i2c);
    if (err != ESP_OK) {
        s_rtc.i2c = NULL;
        return err;
    }

    /* Probe both timekeeping and control registers. The time contents may be
     * unset after first power-up, so only transport success is required here. */
    uint8_t time_regs[7] = {0};
    uint8_t control = 0;
    err = read_registers(DS3231_REG_TIME, time_regs, sizeof(time_regs));
    if (err == ESP_OK) err = read_registers(DS3231_REG_CONTROL, &control, 1);
    if (err != ESP_OK) {
        (void)i2c_master_bus_rm_device(s_rtc.i2c);
        s_rtc.i2c = NULL;
        return err;
    }

    if (enable_1hz_sqw) {
        if (BOARD_RTC_SQW == BOARD_PIN_NC) {
            (void)i2c_master_bus_rm_device(s_rtc.i2c);
            s_rtc.i2c = NULL;
            return ESP_ERR_INVALID_STATE;
        }

        /* RS2:RS1 = 00 selects 1 Hz; INTCN=0 selects square-wave mode.
         * Disable alarm outputs because INT/SQW is a shared physical pin. */
        control &= (uint8_t)~(DS3231_CONTROL_RS2 | DS3231_CONTROL_RS1 |
                              DS3231_CONTROL_INTCN | DS3231_CONTROL_A2IE |
                              DS3231_CONTROL_A1IE);
        err = write_registers(DS3231_REG_CONTROL, &control, 1);
        if (err == ESP_OK) {
            const gpio_config_t sqw_cfg = {
                .pin_bit_mask = 1ULL << BOARD_RTC_SQW,
                .mode = GPIO_MODE_INPUT,
                .pull_up_en = GPIO_PULLUP_DISABLE,
                .pull_down_en = GPIO_PULLDOWN_DISABLE,
                .intr_type = GPIO_INTR_DISABLE,
            };
            err = gpio_config(&sqw_cfg);
        }
        if (err != ESP_OK) {
            (void)i2c_master_bus_rm_device(s_rtc.i2c);
            s_rtc.i2c = NULL;
            return err;
        }
    }

    s_initialized = true;
    ESP_LOGI(TAG, "DS3231 initialized at 0x%02X%s",
             DS3231_I2C_ADDRESS, enable_1hz_sqw ? " (1 Hz SQW enabled)" : "");
    return ESP_OK;
}

esp_err_t ds3231_device_deinit(void)
{
    if (!s_rtc.i2c) {
        s_initialized = false;
        return ESP_OK;
    }

    esp_err_t err = i2c_master_bus_rm_device(s_rtc.i2c);
    if (err == ESP_OK) {
        s_rtc.i2c = NULL;
        s_initialized = false;
    }
    return err;
}

esp_err_t ds3231_device_get_time(struct tm *out)
{
    if (!s_initialized || !out) return ESP_ERR_INVALID_STATE;

    uint8_t r[7] = {0};
    esp_err_t err = read_registers(DS3231_REG_TIME, r, sizeof(r));
    if (err != ESP_OK) return err;

    /* OSF means the oscillator stopped and the calendar is not trustworthy.
     * ds3231_device_set_time() clears OSF after writing a valid date/time. */
    uint8_t status = 0;
    err = read_registers(DS3231_REG_STATUS, &status, 1);
    if (err != ESP_OK) return err;
    if (status & DS3231_STATUS_OSF) return ESP_ERR_INVALID_STATE;

    int second, minute, hour, weekday, day, month, year;
    if (!bcd_to_decimal(r[0] & 0x7F, &second) ||
        !bcd_to_decimal(r[1] & 0x7F, &minute) ||
        !bcd_to_decimal(r[3] & 0x07, &weekday) ||
        !bcd_to_decimal(r[4] & 0x3F, &day) ||
        !bcd_to_decimal(r[5] & 0x1F, &month) ||
        !bcd_to_decimal(r[6], &year)) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    if (r[5] & 0x80) return ESP_ERR_NOT_SUPPORTED; /* Century bit: 2100+. */

    if (r[2] & 0x40) {
        int hour12;
        if (!bcd_to_decimal(r[2] & 0x1F, &hour12) ||
            hour12 < 1 || hour12 > 12) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        hour = hour12 % 12;
        if (r[2] & 0x20) hour += 12;
    } else if (!bcd_to_decimal(r[2] & 0x3F, &hour)) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    const int full_year = 2000 + year;
    if (second > 59 || minute > 59 || hour > 23 ||
        weekday < 1 || weekday > 7 ||
        month < 1 || month > 12 ||
        day < 1 || day > days_in_month(full_year, month - 1)) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    struct tm result = {0};
    result.tm_sec = second;
    result.tm_min = minute;
    result.tm_hour = hour;
    result.tm_wday = (weekday + 6) % 7; /* DS3231: Sunday=1; struct tm: Sunday=0. */
    result.tm_mday = day;
    result.tm_mon = month - 1;
    result.tm_year = full_year - 1900;
    result.tm_yday = calculate_yday(full_year, result.tm_mon, day);
    result.tm_isdst = 0; /* Treat RTC values as UTC. */
    *out = result;
    return ESP_OK;
}

esp_err_t ds3231_device_set_time(const struct tm *value)
{
    if (!s_initialized || !value) return ESP_ERR_INVALID_ARG;

    const int year = value->tm_year + 1900;
    const int month = value->tm_mon;
    if (year < 2000 || year > 2099 ||
        month < 0 || month > 11 ||
        value->tm_mday < 1 ||
        value->tm_mday > days_in_month(year, month) ||
        value->tm_hour < 0 || value->tm_hour > 23 ||
        value->tm_min < 0 || value->tm_min > 59 ||
        value->tm_sec < 0 || value->tm_sec > 59) {
        return ESP_ERR_INVALID_ARG;
    }

    const int weekday = (value->tm_wday >= 0 && value->tm_wday <= 6)
                            ? value->tm_wday
                            : calculate_wday(year, month + 1, value->tm_mday);

    const uint8_t r[7] = {
        decimal_to_bcd(value->tm_sec),
        decimal_to_bcd(value->tm_min),
        decimal_to_bcd(value->tm_hour), /* Always write 24-hour format. */
        decimal_to_bcd(weekday + 1),
        decimal_to_bcd(value->tm_mday),
        decimal_to_bcd(month + 1),
        decimal_to_bcd(year % 100),
    };

    esp_err_t err = write_registers(DS3231_REG_TIME, r, sizeof(r));
    if (err != ESP_OK) return err;

    /* Clear the oscillator-stop flag after a successful time update. */
    uint8_t status = 0;
    err = read_registers(DS3231_REG_STATUS, &status, 1);
    if (err == ESP_OK && (status & DS3231_STATUS_OSF)) {
        status &= (uint8_t)~DS3231_STATUS_OSF;
        err = write_registers(DS3231_REG_STATUS, &status, 1);
    }
    return err;
}

esp_err_t ds3231_device_get_temperature(float *out_c)
{
    if (!s_initialized || !out_c) return ESP_ERR_INVALID_STATE;

    uint8_t r[2] = {0};
    esp_err_t err = read_registers(DS3231_REG_TEMPERATURE, r, sizeof(r));
    if (err != ESP_OK) return err;

    int16_t raw = (int16_t)(((uint16_t)r[0] << 2) | (r[1] >> 6));
    if (raw & 0x0200) raw -= 0x0400;
    *out_c = (float)raw * 0.25f;
    return ESP_OK;
}

ds3231_handle_t ds3231_device_get_handle(void)
{
    return s_initialized ? &s_rtc : NULL;
}
