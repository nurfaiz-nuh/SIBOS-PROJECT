#include "device_data.h"

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define DEVICE_DATA_QUEUE_DEPTH_MAX 32

static SemaphoreHandle_t s_data_mutex;
static QueueHandle_t s_data_queue;
static device_data_snapshot_t s_latest;
static uint32_t s_sequence;
static bool s_has_snapshot;

esp_err_t device_data_init(UBaseType_t queue_depth)
{
    if (queue_depth == 0 || queue_depth > DEVICE_DATA_QUEUE_DEPTH_MAX)
        return ESP_ERR_INVALID_ARG;
    if (s_data_mutex || s_data_queue) return ESP_ERR_INVALID_STATE;

    s_data_mutex = xSemaphoreCreateMutex();
    if (!s_data_mutex) return ESP_ERR_NO_MEM;

    s_data_queue = xQueueCreate(queue_depth, sizeof(device_data_snapshot_t));
    if (!s_data_queue) {
        vSemaphoreDelete(s_data_mutex);
        s_data_mutex = NULL;
        return ESP_ERR_NO_MEM;
    }

    s_sequence = 0;
    s_has_snapshot = false;
    return ESP_OK;
}

esp_err_t device_data_publish(const device_data_snapshot_t *snapshot)
{
    if (!snapshot) return ESP_ERR_INVALID_ARG;
    if (!s_data_mutex || !s_data_queue) return ESP_ERR_INVALID_STATE;

    device_data_snapshot_t next = *snapshot;
    if (next.sampled_at_us == 0) next.sampled_at_us = esp_timer_get_time();

    if (xSemaphoreTake(s_data_mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    next.sequence = ++s_sequence;
    s_latest = next;
    s_has_snapshot = true;

    /* Keep the queue useful for live dashboards: drop the oldest on overflow. */
    if (xQueueSend(s_data_queue, &next, 0) != pdPASS) {
        device_data_snapshot_t discarded;
        (void)xQueueReceive(s_data_queue, &discarded, 0);
        if (xQueueSend(s_data_queue, &next, 0) != pdPASS) {
            xSemaphoreGive(s_data_mutex);
            return ESP_FAIL;
        }
    }

    xSemaphoreGive(s_data_mutex);
    return ESP_OK;
}

esp_err_t device_data_get_snapshot(device_data_snapshot_t *out,
                                   TickType_t wait_ticks)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    if (!s_data_mutex) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_data_mutex, wait_ticks) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    if (!s_has_snapshot) {
        xSemaphoreGive(s_data_mutex);
        return ESP_ERR_NOT_FOUND;
    }

    *out = s_latest;
    xSemaphoreGive(s_data_mutex);
    return ESP_OK;
}

esp_err_t device_data_receive(device_data_snapshot_t *out,
                              TickType_t wait_ticks)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    if (!s_data_queue) return ESP_ERR_INVALID_STATE;
    return xQueueReceive(s_data_queue, out, wait_ticks) == pdPASS
               ? ESP_OK
               : ESP_ERR_TIMEOUT;
}

esp_err_t device_data_clear_queue(void)
{
    if (!s_data_queue) return ESP_ERR_INVALID_STATE;
    return xQueueReset(s_data_queue) == pdPASS ? ESP_OK : ESP_FAIL;
}
