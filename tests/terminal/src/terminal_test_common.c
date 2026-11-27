#include "terminal_test_common.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static SemaphoreHandle_t s_driver_mutex;
static atomic_flag s_mutex_creation_guard = ATOMIC_FLAG_INIT;

esp_err_t terminal_test_lock_take(void)
{
    /*
     * Lazy creation is guarded by an atomic flag, so the first calls from
     * Core 0 and Core 1 cannot race and create two different mutexes.
     */
    while (atomic_flag_test_and_set_explicit(&s_mutex_creation_guard,
                                              memory_order_acquire)) {
        /* Delay rather than yield: a higher-priority waiter must not
         * starve the lower-priority task that owns the initialization guard. */
        vTaskDelay(1);
    }

    if (s_driver_mutex == NULL) {
        s_driver_mutex = xSemaphoreCreateMutex();
    }

    atomic_flag_clear_explicit(&s_mutex_creation_guard, memory_order_release);

    if (s_driver_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    return xSemaphoreTake(s_driver_mutex, portMAX_DELAY) == pdTRUE
               ? ESP_OK
               : ESP_ERR_TIMEOUT;
}

void terminal_test_lock_give(void)
{
    if (s_driver_mutex != NULL) {
        (void)xSemaphoreGive(s_driver_mutex);
    }
}

esp_err_t terminal_test_snapshot_load(device_data_snapshot_t *snapshot)
{
    if (snapshot == NULL) return ESP_ERR_INVALID_ARG;

    memset(snapshot, 0, sizeof(*snapshot));
    esp_err_t err = device_data_get_snapshot(snapshot, 0);
    return (err == ESP_ERR_NOT_FOUND) ? ESP_OK : err;
}

esp_err_t terminal_test_snapshot_publish(device_data_snapshot_t *snapshot)
{
    if (snapshot == NULL) return ESP_ERR_INVALID_ARG;
    snapshot->sampled_at_us = esp_timer_get_time();
    return device_data_publish(snapshot);
}
