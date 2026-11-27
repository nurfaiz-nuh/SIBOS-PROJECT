#pragma once
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t pzem017_test_start(void);
esp_err_t pzem017_test_poll(void);
esp_err_t pzem017_test_stop(void);
bool pzem017_test_is_started(void);

#ifdef __cplusplus
}
#endif
