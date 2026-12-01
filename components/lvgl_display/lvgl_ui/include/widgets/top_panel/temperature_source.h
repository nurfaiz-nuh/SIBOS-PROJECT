#ifndef TOP_PANEL_TEMPERATURE_SOURCE_H
#define TOP_PANEL_TEMPERATURE_SOURCE_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TOP_PANEL_TEMPERATURE_RTC_DS3231 = 0,
    TOP_PANEL_TEMPERATURE_ESP32_S3,
    TOP_PANEL_TEMPERATURE_DS18B20,
} top_panel_temperature_source_t;

void top_panel_temperature_source_init(void);
void top_panel_temperature_source_set(top_panel_temperature_source_t source);
top_panel_temperature_source_t top_panel_temperature_source_get(void);
const char *top_panel_temperature_source_name(top_panel_temperature_source_t source);
esp_err_t top_panel_temperature_read(float *out_celsius);

#ifdef __cplusplus
}
#endif

#endif /* TOP_PANEL_TEMPERATURE_SOURCE_H */
