#include "terminal_tests.h"

#include "project_config.h"
#include "esp_log.h"

#if SIBOS_CFG_TERMINAL_TESTS_INA226
#include "ina226_test.h"
#endif
#if SIBOS_CFG_TERMINAL_TESTS_DS3231
#include "ds3231_test.h"
#endif
#if SIBOS_CFG_TERMINAL_TESTS_DS18B20
#include "ds18b20_test.h"
#endif
#if SIBOS_CFG_TERMINAL_TESTS_SD_CARD
#include "sd_card_test.h"
#endif
#if SIBOS_CFG_TERMINAL_TESTS_PZEM004T
#include "pzem004t_test.h"
#endif
#if SIBOS_CFG_TERMINAL_TESTS_PZEM017
#include "pzem017_test.h"
#endif


static const char *TAG = "terminal_tests";

#if SIBOS_CFG_TERMINAL_TESTS_INA226 || SIBOS_CFG_TERMINAL_TESTS_DS3231 || \
    SIBOS_CFG_TERMINAL_TESTS_DS18B20 || SIBOS_CFG_TERMINAL_TESTS_SD_CARD || \
    SIBOS_CFG_TERMINAL_TESTS_PZEM004T || SIBOS_CFG_TERMINAL_TESTS_PZEM017
static esp_err_t remember_first_error(esp_err_t first, esp_err_t current)
{
    return (first == ESP_OK && current != ESP_OK) ? current : first;
}
#endif

esp_err_t terminal_tests_start_enabled(void)
{
    esp_err_t first_error = ESP_OK;
    unsigned selected = 0;
    unsigned started = 0;

#if SIBOS_CFG_TERMINAL_TESTS_INA226
    selected++;
    esp_err_t ina_err = ina226_test_start();
    first_error = remember_first_error(first_error, ina_err);
    if (ina_err == ESP_OK) started++;
#endif
#if SIBOS_CFG_TERMINAL_TESTS_DS3231
    selected++;
    esp_err_t rtc_err = ds3231_test_start();
    first_error = remember_first_error(first_error, rtc_err);
    if (rtc_err == ESP_OK) started++;
#endif
#if SIBOS_CFG_TERMINAL_TESTS_DS18B20
    selected++;
    esp_err_t ds18b20_err = ds18b20_test_start();
    first_error = remember_first_error(first_error, ds18b20_err);
    if (ds18b20_err == ESP_OK) started++;
#endif
#if SIBOS_CFG_TERMINAL_TESTS_SD_CARD
    selected++;
    esp_err_t sd_err = sd_card_test_start();
    first_error = remember_first_error(first_error, sd_err);
    if (sd_err == ESP_OK) started++;
#endif
#if SIBOS_CFG_TERMINAL_TESTS_PZEM004T
    selected++;
    esp_err_t ac_err = pzem004t_test_start();
    first_error = remember_first_error(first_error, ac_err);
    if (ac_err == ESP_OK) started++;
#endif
#if SIBOS_CFG_TERMINAL_TESTS_PZEM017
    selected++;
    esp_err_t dc_err = pzem017_test_start();
    first_error = remember_first_error(first_error, dc_err);
    if (dc_err == ESP_OK) started++;
#endif

    if (selected == 0) {
        ESP_LOGW(TAG, "No terminal device tests are selected in menuconfig");
        return ESP_ERR_NOT_SUPPORTED;
    }

    ESP_LOGI(TAG, "Device test startup complete: %u/%u devices initialized",
             started, selected);
    return first_error;
}

esp_err_t terminal_tests_poll_enabled(void)
{
    esp_err_t first_error = ESP_OK;
    unsigned polled = 0;

#if SIBOS_CFG_TERMINAL_TESTS_INA226
    polled++;
    first_error = remember_first_error(
        first_error,
        ina226_test_is_started() ? ina226_test_poll() : ina226_test_start());
#endif
#if SIBOS_CFG_TERMINAL_TESTS_DS3231
    polled++;
    first_error = remember_first_error(
        first_error,
        ds3231_test_is_started() ? ds3231_test_poll() : ds3231_test_start());
#endif
#if SIBOS_CFG_TERMINAL_TESTS_DS18B20
    polled++;
    first_error = remember_first_error(
        first_error,
        ds18b20_test_is_started() ? ds18b20_test_poll() : ds18b20_test_start());
#endif
#if SIBOS_CFG_TERMINAL_TESTS_SD_CARD
    polled++;
    first_error = remember_first_error(
        first_error,
        sd_card_test_is_started() ? sd_card_test_poll() : sd_card_test_start());
#endif
#if SIBOS_CFG_TERMINAL_TESTS_PZEM004T
    polled++;
    first_error = remember_first_error(
        first_error,
        pzem004t_test_is_started() ? pzem004t_test_poll() : pzem004t_test_start());
#endif
#if SIBOS_CFG_TERMINAL_TESTS_PZEM017
    polled++;
    first_error = remember_first_error(
        first_error,
        pzem017_test_is_started() ? pzem017_test_poll() : pzem017_test_start());
#endif

    return polled == 0 ? ESP_ERR_NOT_SUPPORTED : first_error;
}

esp_err_t terminal_tests_stop_enabled(void)
{
    esp_err_t first_error = ESP_OK;

#if SIBOS_CFG_TERMINAL_TESTS_INA226
    first_error = remember_first_error(first_error, ina226_test_stop());
#endif
#if SIBOS_CFG_TERMINAL_TESTS_DS3231
    first_error = remember_first_error(first_error, ds3231_test_stop());
#endif
#if SIBOS_CFG_TERMINAL_TESTS_DS18B20
    first_error = remember_first_error(first_error, ds18b20_test_stop());
#endif
#if SIBOS_CFG_TERMINAL_TESTS_SD_CARD
    first_error = remember_first_error(first_error, sd_card_test_stop());
#endif
#if SIBOS_CFG_TERMINAL_TESTS_PZEM004T
    first_error = remember_first_error(first_error, pzem004t_test_stop());
#endif
#if SIBOS_CFG_TERMINAL_TESTS_PZEM017
    first_error = remember_first_error(first_error, pzem017_test_stop());
#endif

    return first_error;
}

uint32_t terminal_tests_poll_interval_ms(void)
{
    return SIBOS_CFG_TERMINAL_TESTS_POLL_INTERVAL_MS;
}
