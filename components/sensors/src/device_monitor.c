#include "device_monitor.h"
#include "project_config.h"

#include <string.h>


#if SIBOS_CFG_DEVICES_ENABLE_ESP32_TEMP_SENSOR
#include "driver/temperature_sensor.h"
#endif
#if SIBOS_CFG_DEVICES_ENABLE_DS18B20
#include "board_config.h"
#include "ds18b20.h"
#include "onewire_bus.h"
#endif

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"


#if SIBOS_CFG_DEVICES_ENABLE_DS3231
#include "ds3231_device.h"
#endif
#if SIBOS_CFG_DEVICES_ENABLE_INA226
#include "ina226_device.h"
#endif
#if SIBOS_CFG_DEVICES_ENABLE_PZEM004T
#include "pzem004t.h"
#endif
#if SIBOS_CFG_DEVICES_ENABLE_PZEM017
#include "pzem017.h"
#endif
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
#include "sd_card.h"
#endif


#define DEVICE_RETRY_INTERVAL_US ((int64_t)SIBOS_CFG_DEVICES_RETRY_INTERVAL_MS * 1000LL)
#define DEVICE_MAX_CONSECUTIVE_FAILURES ((uint32_t)SIBOS_CFG_DEVICES_MAX_CONSECUTIVE_FAILURES)

typedef enum {
    MONITOR_RTC = 0,
    MONITOR_INA226,
    MONITOR_PZEM004T,
    MONITOR_PZEM017,
    MONITOR_DEVICE_COUNT
} monitor_device_id_t;

typedef struct {
    device_status_t status;
    esp_err_t last_error;
    uint32_t init_attempts;
    uint32_t consecutive_failures;
    int64_t last_success_us;
    int64_t next_retry_us;
} device_runtime_t;

static const char *TAG = "device_monitor";
static const char *const DEVICE_NAMES[MONITOR_DEVICE_COUNT] = {
    "DS3231", "INA226", "PZEM-004T", "PZEM-017"
};

static device_monitor_config_t s_cfg;
static device_runtime_t s_runtime[MONITOR_DEVICE_COUNT];
static bool s_initialized;
static device_data_snapshot_t s_latest;
static QueueHandle_t s_rtc_set_queue;

#if SIBOS_CFG_DEVICES_ENABLE_ESP32_TEMP_SENSOR
static temperature_sensor_handle_t s_mcu_temperature_sensor;
static bool s_mcu_temperature_sensor_enabled;
#endif
static int64_t s_mcu_temperature_retry_us;

#if SIBOS_CFG_DEVICES_ENABLE_DS18B20
static onewire_bus_handle_t s_ds18b20_bus;
static ds18b20_device_handle_t s_ds18b20_sensor;
#endif
static int64_t s_ds18b20_retry_us;

#if SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE
static time_t s_qemu_dummy_rtc_base_epoch;
static int64_t s_qemu_dummy_rtc_base_us;
static bool s_qemu_dummy_rtc_initialized;

static void qemu_dummy_rtc_set_base(const struct tm *value, int64_t now_us)
{
    if (value == NULL) {
        return;
    }

    struct tm normalized = *value;
    normalized.tm_isdst = -1;
    const time_t epoch = mktime(&normalized);
    if (epoch == (time_t)-1) {
        ESP_LOGE(TAG, "Invalid QEMU dummy RTC base time");
        return;
    }

    s_qemu_dummy_rtc_base_epoch = epoch;
    s_qemu_dummy_rtc_base_us = now_us;
    s_qemu_dummy_rtc_initialized = true;
}

static esp_err_t qemu_dummy_rtc_get_time(struct tm *out, int64_t now_us)
{
    if (out == NULL || !s_qemu_dummy_rtc_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    const int64_t elapsed_seconds =
        (now_us - s_qemu_dummy_rtc_base_us) / 1000000LL;
    const time_t current_epoch =
        s_qemu_dummy_rtc_base_epoch + (time_t)elapsed_seconds;
    return localtime_r(&current_epoch, out) != NULL ? ESP_OK : ESP_FAIL;
}
#endif


const char *device_status_name(device_status_t status)
{
    switch (status) {
    case DEVICE_STATUS_DISABLED: return "DISABLED";
    case DEVICE_STATUS_UNINITIALIZED: return "UNINITIALIZED";
    case DEVICE_STATUS_READY: return "READY";
    case DEVICE_STATUS_UNAVAILABLE: return "UNAVAILABLE";
    case DEVICE_STATUS_RECOVERING: return "RECOVERING";
    default: return "UNKNOWN";
    }
}

static void set_status(monitor_device_id_t id, device_status_t status)
{
    device_runtime_t *runtime = &s_runtime[id];
    if (runtime->status == status) return;

    device_status_t previous = runtime->status;
    runtime->status = status;

    if (status == DEVICE_STATUS_READY) {
        ESP_LOGI(TAG, "%s: %s -> READY", DEVICE_NAMES[id], device_status_name(previous));
    } else if (status == DEVICE_STATUS_RECOVERING) {
        ESP_LOGW(TAG, "%s: checking/recovering communication", DEVICE_NAMES[id]);
    } else if (status == DEVICE_STATUS_UNAVAILABLE) {
        ESP_LOGW(TAG, "%s: unavailable; retry scheduled", DEVICE_NAMES[id]);
    } else if (status == DEVICE_STATUS_DISABLED) {
        ESP_LOGI(TAG, "%s: disabled", DEVICE_NAMES[id]);
    }
}

static esp_err_t initialize_device(monitor_device_id_t id)
{
    switch (id) {
    case MONITOR_RTC:
#if SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE
        return ESP_OK;
#elif SIBOS_CFG_DEVICES_ENABLE_DS3231
        return ds3231_device_init(s_cfg.enable_1hz_sqw);
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif

    case MONITOR_INA226:
#if SIBOS_CFG_DEVICES_ENABLE_INA226
    {
        ina226_device_config_t config = {
            .address = s_cfg.ina226_address,
            .shunt_resistance_ohms = s_cfg.ina226_shunt_resistance_ohms,
            .maximum_current_amps = s_cfg.ina226_maximum_current_amps,
        };
        return ina226_device_init(&config);
    }
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif

    case MONITOR_PZEM004T:
#if SIBOS_CFG_DEVICES_ENABLE_PZEM004T
    {
        pzem004t_config_t config = s_cfg.pzem004t;
        if (config.tx_gpio == 0 && config.rx_gpio == 0)
            config = pzem004t_default_config();
        return pzem004t_init(&config);
    }
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif

    case MONITOR_PZEM017:
#if SIBOS_CFG_DEVICES_ENABLE_PZEM017
    {
        pzem017_config_t config = s_cfg.pzem017;
        if (config.tx_gpio == 0 && config.rx_gpio == 0)
            config = pzem017_default_config();
        return pzem017_init(&config);
    }
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif

    default:
        return ESP_ERR_INVALID_ARG;
    }
}

static esp_err_t deinitialize_device(monitor_device_id_t id)
{
    switch (id) {
    case MONITOR_RTC:
#if SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE
        return ESP_OK;
#elif SIBOS_CFG_DEVICES_ENABLE_DS3231
        return ds3231_device_deinit();
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif
    case MONITOR_INA226:
#if SIBOS_CFG_DEVICES_ENABLE_INA226
        return ina226_device_deinit();
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif
    case MONITOR_PZEM004T:
#if SIBOS_CFG_DEVICES_ENABLE_PZEM004T
        return pzem004t_deinit();
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif
    case MONITOR_PZEM017:
#if SIBOS_CFG_DEVICES_ENABLE_PZEM017
        return pzem017_deinit();
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif
    default:
        return ESP_ERR_INVALID_ARG;
    }
}

static esp_err_t read_device(monitor_device_id_t id)
{
    switch (id) {
    case MONITOR_RTC:
#if SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE
    {
        struct tm now = {0};
        const esp_err_t time_error =
            qemu_dummy_rtc_get_time(&now, esp_timer_get_time());
        if (time_error != ESP_OK) {
            s_latest.rtc_time_valid = false;
            s_latest.rtc_temperature_valid = false;
            return time_error;
        }

        s_latest.date_time = now;
        s_latest.rtc_time_valid = true;
        s_latest.rtc_temperature_c = 32.8f;
        s_latest.rtc_temperature_valid = true;
        return ESP_OK;
    }
#elif SIBOS_CFG_DEVICES_ENABLE_DS3231
    {
        struct tm now = {0};
        float temperature = 0.0f;
        esp_err_t time_err = ds3231_device_get_time(&now);
        esp_err_t temp_err = ds3231_device_get_temperature(&temperature);

        s_latest.rtc_time_valid = (time_err == ESP_OK);
        s_latest.rtc_temperature_valid = (temp_err == ESP_OK);
        if (time_err == ESP_OK) s_latest.date_time = now;
        if (temp_err == ESP_OK) s_latest.rtc_temperature_c = temperature;
        return (time_err != ESP_OK) ? time_err : temp_err;
    }
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif

    case MONITOR_INA226:
#if SIBOS_CFG_DEVICES_ENABLE_INA226
    {
        ina226_measurements_t measurements;
        esp_err_t err = ina226_device_read(&measurements);
        if (err == ESP_OK) {
            s_latest.ina226 = (device_ina226_measurements_t) {
                .bus_voltage_v = measurements.bus_voltage_v,
                .shunt_voltage_v = measurements.shunt_voltage_v,
                .current_a = measurements.current_a,
                .power_w = measurements.power_w,
            };
        }
        return err;
    }
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif

    case MONITOR_PZEM004T:
#if SIBOS_CFG_DEVICES_ENABLE_PZEM004T
    {
        pzem004t_measurements_t measurements;
        bool device_responded = false;
        esp_err_t err = pzem004t_read_ex(&measurements, &device_responded);
        s_latest.pzem004t_responding = device_responded;
        if (err == ESP_OK) {
            s_latest.pzem004t = (device_pzem004t_measurements_t) {
                .voltage_v = measurements.voltage_v,
                .current_a = measurements.current_a,
                .active_power_w = measurements.active_power_w,
                .energy_wh = measurements.energy_wh,
                .frequency_hz = measurements.frequency_hz,
                .power_factor = measurements.power_factor,
                .alarm = measurements.alarm,
            };
        }
        return err;
    }
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif

    case MONITOR_PZEM017:
#if SIBOS_CFG_DEVICES_ENABLE_PZEM017
    {
        pzem017_measurements_t measurements;
        bool device_responded = false;
        esp_err_t err = pzem017_read_ex(&measurements, &device_responded);
        s_latest.pzem017_responding = device_responded;
        if (err == ESP_OK) {
            s_latest.pzem017 = (device_pzem017_measurements_t) {
                .voltage_v = measurements.voltage_v,
                .current_a = measurements.current_a,
                .power_w = measurements.power_w,
                .energy_wh = measurements.energy_wh,
                .high_voltage_alarm = measurements.high_voltage_alarm,
                .low_voltage_alarm = measurements.low_voltage_alarm,
            };
        }
        return err;
    }
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif

    default:
        return ESP_ERR_INVALID_ARG;
    }
}

static void initialize_if_due(monitor_device_id_t id, int64_t now_us)
{
    device_runtime_t *runtime = &s_runtime[id];

    if (runtime->status == DEVICE_STATUS_DISABLED ||
        runtime->status == DEVICE_STATUS_READY ||
        runtime->status == DEVICE_STATUS_RECOVERING)
        return;

    if (runtime->status == DEVICE_STATUS_UNAVAILABLE &&
        now_us < runtime->next_retry_us)
        return;

    set_status(id, DEVICE_STATUS_RECOVERING);
    runtime->init_attempts++;

    esp_err_t err = initialize_device(id);
    runtime->last_error = err;

    if (err == ESP_OK) {
        runtime->consecutive_failures = 0;
        runtime->next_retry_us = 0;
        ESP_LOGI(TAG, "%s interface initialized; probing device", DEVICE_NAMES[id]);
    } else {
        runtime->next_retry_us = now_us + DEVICE_RETRY_INTERVAL_US;
        set_status(id, DEVICE_STATUS_UNAVAILABLE);
        ESP_LOGW(TAG, "%s initialization attempt %lu failed: %s",
                 DEVICE_NAMES[id],
                 (unsigned long)runtime->init_attempts,
                 esp_err_to_name(err));
    }
}

static void set_read_validity(monitor_device_id_t id, esp_err_t err)
{
    switch (id) {
    case MONITOR_RTC:
        s_latest.rtc_last_error = err;
        break;
    case MONITOR_INA226:
        s_latest.ina226_last_error = err;
        s_latest.ina226_valid = (err == ESP_OK);
        break;
    case MONITOR_PZEM004T:
        s_latest.pzem004t_last_error = err;
        s_latest.pzem004t_valid = (err == ESP_OK);
        break;
    case MONITOR_PZEM017:
        s_latest.pzem017_last_error = err;
        s_latest.pzem017_valid = (err == ESP_OK);
        break;
    default:
        break;
    }
}

static void poll_device(monitor_device_id_t id, int64_t now_us)
{
    device_runtime_t *runtime = &s_runtime[id];
    if (runtime->status != DEVICE_STATUS_READY &&
        runtime->status != DEVICE_STATUS_RECOVERING)
        return;

    esp_err_t err = read_device(id);
    set_read_validity(id, err);
    runtime->last_error = err;

    if (err == ESP_OK) {
        runtime->consecutive_failures = 0;
        runtime->last_success_us = now_us;
        runtime->next_retry_us = 0;
        set_status(id, DEVICE_STATUS_READY);
        return;
    }

    /*
     * A CRC-valid reply from the expected PZEM slave is a successful
     * communication probe even if its Modbus exception or payload prevents
     * a measurement update. Keep the UART interface initialized and keep
     * polling; do not run communication recovery for a data-only failure.
     */
    const bool pzem_responded =
        (id == MONITOR_PZEM004T && s_latest.pzem004t_responding) ||
        (id == MONITOR_PZEM017 && s_latest.pzem017_responding);
    if (pzem_responded) {
        runtime->consecutive_failures = 0;
        runtime->next_retry_us = 0;
        set_status(id, DEVICE_STATUS_READY);
        return;
    }

    runtime->consecutive_failures++;
    set_status(id, DEVICE_STATUS_RECOVERING);

    if (runtime->consecutive_failures < DEVICE_MAX_CONSECUTIVE_FAILURES)
        return;

    ESP_LOGW(TAG, "%s failed %u consecutive polls; reinitializing",
             DEVICE_NAMES[id], (unsigned)runtime->consecutive_failures);

    esp_err_t deinit_err = deinitialize_device(id);
    if (deinit_err != ESP_OK) {
        ESP_LOGW(TAG, "%s deinitialization during recovery failed: %s",
                 DEVICE_NAMES[id], esp_err_to_name(deinit_err));
    }

    runtime->consecutive_failures = 0;
    runtime->next_retry_us = now_us + DEVICE_RETRY_INTERVAL_US;
    set_status(id, DEVICE_STATUS_UNAVAILABLE);
}

static esp_err_t install_mcu_temperature_sensor(void)
{
#if SIBOS_CFG_DEVICES_ENABLE_ESP32_TEMP_SENSOR
    if (s_mcu_temperature_sensor_enabled && s_mcu_temperature_sensor != NULL) {
        return ESP_OK;
    }

    const temperature_sensor_config_t config =
        TEMPERATURE_SENSOR_CONFIG_DEFAULT(10, 50);

    esp_err_t error = temperature_sensor_install(&config, &s_mcu_temperature_sensor);
    if (error != ESP_OK) {
        s_mcu_temperature_sensor = NULL;
        return error;
    }

    error = temperature_sensor_enable(s_mcu_temperature_sensor);
    if (error != ESP_OK) {
        (void)temperature_sensor_uninstall(s_mcu_temperature_sensor);
        s_mcu_temperature_sensor = NULL;
        return error;
    }

    s_mcu_temperature_sensor_enabled = true;
    ESP_LOGI(TAG, "ESP32-S3 internal temperature sensor enabled");
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static void poll_mcu_temperature_sensor(int64_t now_us)
{
#if SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE
    (void)now_us;
    s_latest.mcu_temperature_c = 56.9f;
    s_latest.mcu_temperature_valid = true;
    s_latest.mcu_temperature_last_error = ESP_OK;
#elif SIBOS_CFG_DEVICES_ENABLE_ESP32_TEMP_SENSOR
    if (s_mcu_temperature_sensor == NULL || !s_mcu_temperature_sensor_enabled) {
        if (now_us < s_mcu_temperature_retry_us) {
            return;
        }

        esp_err_t init_error = install_mcu_temperature_sensor();
        if (init_error != ESP_OK) {
            s_latest.mcu_temperature_valid = false;
            s_latest.mcu_temperature_last_error = init_error;
            s_mcu_temperature_retry_us = now_us + DEVICE_RETRY_INTERVAL_US;
            ESP_LOGW(TAG, "ESP32-S3 temperature sensor init failed: %s",
                     esp_err_to_name(init_error));
            return;
        }
    }

    float temperature_c = 0.0f;
    esp_err_t error =
        temperature_sensor_get_celsius(s_mcu_temperature_sensor, &temperature_c);

    s_latest.mcu_temperature_valid = (error == ESP_OK);
    s_latest.mcu_temperature_last_error = error;
    if (error == ESP_OK) {
        s_latest.mcu_temperature_c = temperature_c;
        s_mcu_temperature_retry_us = 0;
    } else {
        s_mcu_temperature_retry_us = now_us + DEVICE_RETRY_INTERVAL_US;
        ESP_LOGW(TAG, "ESP32-S3 temperature read failed: %s",
                 esp_err_to_name(error));
    }
#else
    (void)now_us;
    s_latest.mcu_temperature_valid = false;
    s_latest.mcu_temperature_last_error = ESP_ERR_NOT_SUPPORTED;
#endif
}

#if SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE
static void poll_ds18b20_sensor(int64_t now_us)
{
    (void)now_us;
    s_latest.ds18b20_temperature_valid = false;
    s_latest.ds18b20_temperature_last_error = ESP_ERR_NOT_FOUND;
}
#elif SIBOS_CFG_DEVICES_ENABLE_DS18B20
static esp_err_t install_ds18b20_sensor(void)
{
    if (s_ds18b20_sensor != NULL) {
        return ESP_OK;
    }

    if (s_ds18b20_bus == NULL) {
        const onewire_bus_config_t bus_config = {
            .bus_gpio_num = BOARD_DALLAS_SENSE,
            .flags = {
                .en_pull_up = true,
            },
        };
        const onewire_bus_rmt_config_t rmt_config = {
            .max_rx_bytes = 10,
        };

        esp_err_t error =
            onewire_new_bus_rmt(&bus_config, &rmt_config, &s_ds18b20_bus);
        if (error != ESP_OK) {
            s_ds18b20_bus = NULL;
            return error;
        }

        ESP_LOGI(TAG, "DS18B20 1-Wire RMT bus installed on GPIO%d",
                 (int)BOARD_DALLAS_SENSE);
    }

    const ds18b20_config_t sensor_config = {};
    esp_err_t error = ds18b20_new_device_from_bus(
        s_ds18b20_bus, &sensor_config, &s_ds18b20_sensor);
    if (error != ESP_OK) {
        s_ds18b20_sensor = NULL;
        return error;
    }

    /*
     * 10-bit conversion takes about 200 ms and provides 0.25 C resolution,
     * leaving the shared 1-second monitor cycle responsive for other devices.
     */
    error = ds18b20_set_resolution(s_ds18b20_sensor,
                                   DS18B20_RESOLUTION_10B);
    if (error != ESP_OK) {
        (void)ds18b20_del_device(s_ds18b20_sensor);
        s_ds18b20_sensor = NULL;
        return error;
    }

    ESP_LOGI(TAG, "DS18B20 sensor initialized (10-bit resolution)");
    return ESP_OK;
}

static void poll_ds18b20_sensor(int64_t now_us)
{
    if (s_ds18b20_sensor == NULL) {
        if (now_us < s_ds18b20_retry_us) {
            return;
        }

        esp_err_t init_error = install_ds18b20_sensor();
        if (init_error != ESP_OK) {
            s_latest.ds18b20_temperature_valid = false;
            s_latest.ds18b20_temperature_last_error = init_error;
            s_ds18b20_retry_us = now_us + DEVICE_RETRY_INTERVAL_US;
            ESP_LOGW(TAG, "DS18B20 initialization failed: %s",
                     esp_err_to_name(init_error));
            return;
        }
    }

    float temperature_c = 0.0f;
    esp_err_t error = ds18b20_trigger_temperature_conversion(s_ds18b20_sensor);
    if (error == ESP_OK) {
        error = ds18b20_get_temperature(s_ds18b20_sensor, &temperature_c);
    }

    s_latest.ds18b20_temperature_valid = (error == ESP_OK);
    s_latest.ds18b20_temperature_last_error = error;
    if (error == ESP_OK) {
        s_latest.ds18b20_temperature_c = temperature_c;
        s_ds18b20_retry_us = 0;
    } else {
        ESP_LOGW(TAG, "DS18B20 temperature read failed: %s",
                 esp_err_to_name(error));
    }
}
#else
static void poll_ds18b20_sensor(int64_t now_us)
{
    (void)now_us;
    s_latest.ds18b20_temperature_valid = false;
    s_latest.ds18b20_temperature_last_error = ESP_ERR_NOT_SUPPORTED;
}
#endif

static void copy_runtime_to_snapshot(void)
{
    const device_runtime_t *rtc = &s_runtime[MONITOR_RTC];
    s_latest.rtc_status = rtc->status;
    s_latest.rtc_last_error = rtc->last_error;
    s_latest.rtc_init_attempts = rtc->init_attempts;
    s_latest.rtc_consecutive_failures = rtc->consecutive_failures;
    s_latest.rtc_last_success_us = rtc->last_success_us;
    s_latest.rtc_next_retry_us = rtc->next_retry_us;

    const device_runtime_t *ina = &s_runtime[MONITOR_INA226];
    s_latest.ina226_status = ina->status;
    s_latest.ina226_last_error = ina->last_error;
    s_latest.ina226_init_attempts = ina->init_attempts;
    s_latest.ina226_consecutive_failures = ina->consecutive_failures;
    s_latest.ina226_last_success_us = ina->last_success_us;
    s_latest.ina226_next_retry_us = ina->next_retry_us;

    const device_runtime_t *ac = &s_runtime[MONITOR_PZEM004T];
    s_latest.pzem004t_status = ac->status;
    s_latest.pzem004t_last_error = ac->last_error;
    s_latest.pzem004t_init_attempts = ac->init_attempts;
    s_latest.pzem004t_consecutive_failures = ac->consecutive_failures;
    s_latest.pzem004t_last_success_us = ac->last_success_us;
    s_latest.pzem004t_next_retry_us = ac->next_retry_us;

    const device_runtime_t *dc = &s_runtime[MONITOR_PZEM017];
    s_latest.pzem017_status = dc->status;
    s_latest.pzem017_last_error = dc->last_error;
    s_latest.pzem017_init_attempts = dc->init_attempts;
    s_latest.pzem017_consecutive_failures = dc->consecutive_failures;
    s_latest.pzem017_last_success_us = dc->last_success_us;
    s_latest.pzem017_next_retry_us = dc->next_retry_us;
}

device_monitor_config_t device_monitor_default_config(void)
{
    return (device_monitor_config_t) {
        .enable_ds3231 = SIBOS_CFG_DEVICES_ENABLE_DS3231,
        .enable_1hz_sqw = SIBOS_CFG_DEVICES_ENABLE_DS3231_SQW,
        .enable_ina226 = SIBOS_CFG_DEVICES_ENABLE_INA226,
        .ina226_address = 0x40, /* INA226 default A0=A1=GND */
        .ina226_shunt_resistance_ohms =
            (float)SIBOS_CFG_DEVICES_INA226_SHUNT_MILLIOHMS / 1000.0f,
        .ina226_maximum_current_amps =
            (float)SIBOS_CFG_DEVICES_INA226_MAX_CURRENT_MA / 1000.0f,
        .enable_pzem004t = SIBOS_CFG_DEVICES_ENABLE_PZEM004T,
        .enable_pzem017 = SIBOS_CFG_DEVICES_ENABLE_PZEM017,
        .poll_interval_ms = SIBOS_CFG_DEVICES_POLL_INTERVAL_MS,
#if SIBOS_CFG_DEVICES_ENABLE_PZEM004T
        .pzem004t = {0},
#endif
#if SIBOS_CFG_DEVICES_ENABLE_PZEM017
        .pzem017 = {0},
#endif
    };
}

esp_err_t device_monitor_init(const device_monitor_config_t *config)
{
    if (!config || config->poll_interval_ms == 0) return ESP_ERR_INVALID_ARG;
    if (s_initialized) return ESP_ERR_INVALID_STATE;

#if !SIBOS_CFG_DEVICES_ENABLE_DS3231
    if (config->enable_ds3231) return ESP_ERR_NOT_SUPPORTED;
#endif
#if !SIBOS_CFG_DEVICES_ENABLE_INA226
    if (config->enable_ina226) return ESP_ERR_NOT_SUPPORTED;
#endif
#if !SIBOS_CFG_DEVICES_ENABLE_PZEM004T
    if (config->enable_pzem004t) return ESP_ERR_NOT_SUPPORTED;
#endif
#if !SIBOS_CFG_DEVICES_ENABLE_PZEM017
    if (config->enable_pzem017) return ESP_ERR_NOT_SUPPORTED;
#endif

    if (config->enable_ina226 &&
        (config->ina226_shunt_resistance_ohms <= 0.0f ||
         config->ina226_maximum_current_amps <= 0.0f))
        return ESP_ERR_INVALID_ARG;

    s_cfg = *config;
#if SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE
    s_cfg.enable_ds3231 = true;
    const struct tm qemu_start_time = {
        .tm_sec = SIBOS_CFG_QEMU_DUMMY_RTC_START_SECOND,
        .tm_min = SIBOS_CFG_QEMU_DUMMY_RTC_START_MINUTE,
        .tm_hour = SIBOS_CFG_QEMU_DUMMY_RTC_START_HOUR,
        .tm_mday = SIBOS_CFG_QEMU_DUMMY_RTC_START_DAY,
        .tm_mon = SIBOS_CFG_QEMU_DUMMY_RTC_START_MONTH - 1,
        .tm_year = SIBOS_CFG_QEMU_DUMMY_RTC_START_YEAR - 1900,
        .tm_isdst = -1,
    };
    s_qemu_dummy_rtc_initialized = false;
    qemu_dummy_rtc_set_base(&qemu_start_time, esp_timer_get_time());
    ESP_LOGI(TAG,
             "QEMU dummy sensors enabled: DS3231=32.8 C, ESP32-S3=56.9 C, DS18B20=UNAVAILABLE; RTC starts %04d-%02d-%02d %02d:%02d:%02d",
             SIBOS_CFG_QEMU_DUMMY_RTC_START_YEAR,
             SIBOS_CFG_QEMU_DUMMY_RTC_START_MONTH,
             SIBOS_CFG_QEMU_DUMMY_RTC_START_DAY,
             SIBOS_CFG_QEMU_DUMMY_RTC_START_HOUR,
             SIBOS_CFG_QEMU_DUMMY_RTC_START_MINUTE,
             SIBOS_CFG_QEMU_DUMMY_RTC_START_SECOND);
#endif
    memset(&s_latest, 0, sizeof(s_latest));
    memset(s_runtime, 0, sizeof(s_runtime));
    s_mcu_temperature_retry_us = 0;
    s_latest.mcu_temperature_last_error =
        SIBOS_CFG_DEVICES_ENABLE_ESP32_TEMP_SENSOR ? ESP_ERR_NOT_FOUND
                                                : ESP_ERR_NOT_SUPPORTED;
    s_ds18b20_retry_us = 0;
    s_latest.ds18b20_temperature_last_error =
        SIBOS_CFG_DEVICES_ENABLE_DS18B20 ? ESP_ERR_NOT_FOUND
                                      : ESP_ERR_NOT_SUPPORTED;

#if SIBOS_CFG_DEVICES_ENABLE_DS18B20
    s_ds18b20_bus = NULL;
    s_ds18b20_sensor = NULL;
#endif

#if SIBOS_CFG_DEVICES_ENABLE_ESP32_TEMP_SENSOR
    s_mcu_temperature_sensor = NULL;
    s_mcu_temperature_sensor_enabled = false;
#endif

    if (s_cfg.enable_ds3231) {
        s_rtc_set_queue = xQueueCreate(1, sizeof(struct tm));
        if (s_rtc_set_queue == NULL) return ESP_ERR_NO_MEM;
    }

    const bool enabled[MONITOR_DEVICE_COUNT] = {
        s_cfg.enable_ds3231,
#if SIBOS_CFG_DEVICES_ENABLE_INA226
        s_cfg.enable_ina226,
#else
        false,
#endif
#if SIBOS_CFG_DEVICES_ENABLE_PZEM004T
        s_cfg.enable_pzem004t,
#else
        false,
#endif
#if SIBOS_CFG_DEVICES_ENABLE_PZEM017
        s_cfg.enable_pzem017,
#else
        false,
#endif
    };

    for (int i = 0; i < MONITOR_DEVICE_COUNT; ++i) {
        s_runtime[i].status = enabled[i]
                                  ? DEVICE_STATUS_UNINITIALIZED
                                  : DEVICE_STATUS_DISABLED;
        s_runtime[i].last_error = enabled[i]
                                      ? ESP_ERR_NOT_FOUND
                                      : ESP_ERR_INVALID_STATE;
    }

    s_initialized = true;
    ESP_LOGI(TAG,
             "Device monitor started (DS3231=%d INA226=%d PZEM004T=%d PZEM017=%d, poll=%lu ms)",
             enabled[MONITOR_RTC], enabled[MONITOR_INA226],
             enabled[MONITOR_PZEM004T], enabled[MONITOR_PZEM017],
             (unsigned long)s_cfg.poll_interval_ms);
    return ESP_OK;
}

esp_err_t device_monitor_poll_once(void)
{
    if (!s_initialized) return ESP_ERR_INVALID_STATE;

    int64_t now_us = esp_timer_get_time();

    for (int i = 0; i < MONITOR_DEVICE_COUNT; ++i)
        initialize_if_due((monitor_device_id_t)i, now_us);

    for (int i = 0; i < MONITOR_DEVICE_COUNT; ++i)
        poll_device((monitor_device_id_t)i, now_us);

    /* All temperature sensors share this Core-0 snapshot ownership path. */
    poll_mcu_temperature_sensor(now_us);
    poll_ds18b20_sensor(now_us);

    /* The device monitor executes on core0_task; sample its own stack here
     * after device polling, before copying the shared system snapshot. */
    sys_mon_sample_current_task_stack(
        SYS_MON_TASK_CORE0, SYS_MON_CORE0_TASK_STACK_SIZE_BYTES);

    /* Resource monitoring is read-only and shares this Core-0 snapshot.
     * Never mount the SD card just to report its state or capacity. */
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
    const bool sd_enabled = true;
    const bool sd_mounted = sd_card_is_mounted();
#else
    const bool sd_enabled = false;
    const bool sd_mounted = false;
#endif
    (void)sys_mon_collect(&s_latest.system, sd_enabled, sd_mounted, "/sdcard");

#if SIBOS_CFG_QEMU_DUMMY_SENSORS_ENABLE
    /* Virtual RTC writes are applied here on Core 0, just like the hardware path. */
    if (s_rtc_set_queue != NULL) {
        struct tm requested_time;
        if (xQueueReceive(s_rtc_set_queue, &requested_time, 0) == pdTRUE) {
            qemu_dummy_rtc_set_base(&requested_time, now_us);
            s_runtime[MONITOR_RTC].last_error = ESP_OK;
            s_latest.rtc_last_error = ESP_OK;
            if (qemu_dummy_rtc_get_time(&s_latest.date_time, now_us) == ESP_OK) {
                s_latest.rtc_time_valid = true;
                ESP_LOGI(TAG, "QEMU dummy RTC date/time updated from configuration panel");
            } else {
                s_latest.rtc_time_valid = false;
                ESP_LOGE(TAG, "QEMU dummy RTC date/time update failed");
            }
        }
    }
#elif SIBOS_CFG_DEVICES_ENABLE_DS3231
    /* RTC writes originate on Core 1 but execute here on the device-owning Core 0. */
    if (s_rtc_set_queue != NULL && ds3231_device_get_handle() != NULL) {
        struct tm requested_time;
        if (xQueueReceive(s_rtc_set_queue, &requested_time, 0) == pdTRUE) {
            esp_err_t set_err = ds3231_device_set_time(&requested_time);
            s_runtime[MONITOR_RTC].last_error = set_err;
            s_latest.rtc_last_error = set_err;
            if (set_err == ESP_OK) {
                s_latest.date_time = requested_time;
                s_latest.rtc_time_valid = true;
                ESP_LOGI(TAG, "RTC date/time updated from configuration panel");
            } else {
                ESP_LOGE(TAG, "RTC date/time update failed: %s", esp_err_to_name(set_err));
            }
        }
    }
#endif

    copy_runtime_to_snapshot();
    return device_data_publish(&s_latest);
}

void device_monitor_task(void *arg)
{
    (void)arg;
    while (s_initialized) {
        esp_err_t err = device_monitor_poll_once();
        if (err != ESP_OK)
            ESP_LOGW(TAG, "Snapshot publish failed: %s", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(s_cfg.poll_interval_ms));
    }
    vTaskDelete(NULL);
}

esp_err_t device_monitor_request_rtc_set_time(const struct tm *value)
{
    if (value == NULL) return ESP_ERR_INVALID_ARG;
    if (!s_initialized) return ESP_ERR_INVALID_STATE;
    if (!s_cfg.enable_ds3231 || s_rtc_set_queue == NULL) return ESP_ERR_NOT_SUPPORTED;

    if (value->tm_year + 1900 < 2000 || value->tm_year + 1900 > 2099 ||
        value->tm_mon < 0 || value->tm_mon > 11 ||
        value->tm_mday < 1 || value->tm_mday > 31 ||
        value->tm_hour < 0 || value->tm_hour > 23 ||
        value->tm_min < 0 || value->tm_min > 59 ||
        value->tm_sec < 0 || value->tm_sec > 59) {
        return ESP_ERR_INVALID_ARG;
    }

    return xQueueOverwrite(s_rtc_set_queue, value) == pdPASS
               ? ESP_OK
               : ESP_FAIL;
}

void device_monitor_deinit(void)
{
#if SIBOS_CFG_DEVICES_ENABLE_DS18B20
    if (s_ds18b20_sensor != NULL) {
        (void)ds18b20_del_device(s_ds18b20_sensor);
        s_ds18b20_sensor = NULL;
    }
    if (s_ds18b20_bus != NULL) {
        (void)onewire_bus_del(s_ds18b20_bus);
        s_ds18b20_bus = NULL;
    }
#endif
#if SIBOS_CFG_DEVICES_ENABLE_ESP32_TEMP_SENSOR
    if (s_mcu_temperature_sensor != NULL) {
        if (s_mcu_temperature_sensor_enabled) {
            (void)temperature_sensor_disable(s_mcu_temperature_sensor);
        }
        (void)temperature_sensor_uninstall(s_mcu_temperature_sensor);
        s_mcu_temperature_sensor = NULL;
        s_mcu_temperature_sensor_enabled = false;
    }
#endif
    for (int i = 0; i < MONITOR_DEVICE_COUNT; ++i) {
        if (s_runtime[i].status == DEVICE_STATUS_READY ||
            s_runtime[i].status == DEVICE_STATUS_RECOVERING)
            (void)deinitialize_device((monitor_device_id_t)i);
    }
    if (s_rtc_set_queue != NULL) {
        vQueueDelete(s_rtc_set_queue);
        s_rtc_set_queue = NULL;
    }
    s_initialized = false;
}
