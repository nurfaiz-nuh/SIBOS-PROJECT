#include "web_ota.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "web_auth.h"
#include "web_server.h"

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "web_ota";

#define WEB_OTA_STATUS_URI             "/api/ota/status"
#define WEB_OTA_HANDSHAKE_REQUEST_URI  "/api/ota/handshake"
#define WEB_OTA_HANDSHAKE_STATUS_URI   "/api/ota/handshake/status"
#define WEB_OTA_UPDATE_URI             "/api/ota/update"
#define WEB_OTA_PSRAM_RING_BYTES       (64U * 1024U)
#define WEB_OTA_CHUNK_BYTES            (4U * 1024U)
#define WEB_OTA_WRITER_TASK_STACK      6144U
#define WEB_OTA_WRITER_TASK_PRIORITY   2U
#define WEB_OTA_WRITER_CORE            0
#define WEB_OTA_BUFFER_WAIT_MS         1000U
#define WEB_OTA_RECV_TIMEOUT_RETRIES   60U
#define WEB_OTA_STARTUP_TIMEOUT_MS     120000U
#define WEB_OTA_STARTUP_POLL_MS        500U
#define WEB_OTA_RESTART_DELAY_MS       1500U
#define WEB_OTA_HANDSHAKE_WINDOW_MS    15000U
#define WEB_OTA_PIN_ENTRY_WINDOW_MS   120000U
#define WEB_OTA_AUTH_WINDOW_MS        120000U
#define WEB_OTA_PIN_LOCKOUT_MS         30000U
#define WEB_OTA_PIN_MAX_ATTEMPTS           5U
#define WEB_OTA_MONITOR_TASK_STACK     4096U
#define WEB_OTA_MONITOR_TASK_PRIORITY  3U

#define WEB_OTA_BOOT_STORAGE_READY  (1U << 0)
#define WEB_OTA_BOOT_CORE0_READY    (1U << 1)
#define WEB_OTA_BOOT_UI_READY       (1U << 2)
#define WEB_OTA_BOOT_FAILED         (1U << 3)
#define WEB_OTA_BOOT_ALL_READY \
    (WEB_OTA_BOOT_STORAGE_READY | WEB_OTA_BOOT_CORE0_READY | WEB_OTA_BOOT_UI_READY)

static SemaphoreHandle_t s_update_mutex;
static EventGroupHandle_t s_startup_events;

/*
 * Single-producer/single-consumer OTA pipeline:
 *
 *   HTTPD task --recv()--> 64 KiB PSRAM ring
 *   OTA writer --memcpy--> 4 KiB internal SRAM staging buffer
 *   OTA writer --esp_ota_write()--> inactive application partition
 *
 * The HTTP task is the only ring producer. The dedicated writer task is the
 * only consumer. The spinlock protects only indices and state; never hold it
 * while copying bytes, receiving network data, or writing flash.
 */
typedef struct {
    uint8_t *psram_ring;
    uint8_t *internal_staging;
    size_t ring_size;
    size_t read_offset;
    size_t write_offset;
    TaskHandle_t producer_task;
    TaskHandle_t writer_task;
    esp_ota_handle_t ota_handle;
    bool input_finished;
    bool cancelled;
    bool writer_finished;
    esp_err_t writer_error;
    size_t bytes_written;
    size_t total_bytes;
} ota_transfer_context_t;

/* Shared by the Core-0 OTA tasks and the Core-1 Firmware screen poller. */
static web_ota_progress_t s_ota_progress;

/* Only one OTA request can own the shared transfer-state lock at a time. */
static portMUX_TYPE s_transfer_state_lock = portMUX_INITIALIZER_UNLOCKED;

typedef struct {
    char id[WEB_OTA_HANDSHAKE_ID_LENGTH + 1U];
    web_ota_handshake_state_t state;
    TickType_t state_started;
    unsigned failed_attempts;
    esp_err_t last_error;
} ota_handshake_context_t;

static ota_handshake_context_t s_handshake;
static portMUX_TYPE s_handshake_state_lock = portMUX_INITIALIZER_UNLOCKED;

static uint32_t ota_ticks_to_ms(TickType_t ticks)
{
    return (uint32_t)pdTICKS_TO_MS(ticks);
}

static void ota_handshake_refresh_locked(TickType_t now)
{
    const uint32_t elapsed = ota_ticks_to_ms(now - s_handshake.state_started);

    switch (s_handshake.state) {
    case WEB_OTA_HANDSHAKE_WAITING_FOR_DISPLAY:
        if (elapsed >= WEB_OTA_HANDSHAKE_WINDOW_MS) {
            s_handshake.state = WEB_OTA_HANDSHAKE_EXPIRED;
            s_handshake.last_error = ESP_ERR_TIMEOUT;
        }
        break;

    case WEB_OTA_HANDSHAKE_DISPLAY_READY:
        if (elapsed >= WEB_OTA_PIN_ENTRY_WINDOW_MS) {
            s_handshake.state = WEB_OTA_HANDSHAKE_EXPIRED;
            s_handshake.last_error = ESP_ERR_TIMEOUT;
        }
        break;

    case WEB_OTA_HANDSHAKE_AUTHORIZED:
        if (elapsed >= WEB_OTA_AUTH_WINDOW_MS) {
            s_handshake.state = WEB_OTA_HANDSHAKE_EXPIRED;
            s_handshake.last_error = ESP_ERR_TIMEOUT;
        }
        break;

    case WEB_OTA_HANDSHAKE_LOCKED:
        if (elapsed >= WEB_OTA_PIN_LOCKOUT_MS) {
            s_handshake.state = WEB_OTA_HANDSHAKE_IDLE;
            s_handshake.failed_attempts = 0U;
            s_handshake.last_error = ESP_OK;
            memset(s_handshake.id, 0, sizeof(s_handshake.id));
        }
        break;

    case WEB_OTA_HANDSHAKE_IDLE:
    case WEB_OTA_HANDSHAKE_UPLOADING:
    case WEB_OTA_HANDSHAKE_EXPIRED:
    case WEB_OTA_HANDSHAKE_CANCELLED:
    case WEB_OTA_HANDSHAKE_FAILED:
    default:
        break;
    }
}

static void ota_handshake_snapshot_locked(
    web_ota_handshake_status_t *status, TickType_t now)
{
    status->state = s_handshake.state;
    status->failed_attempts = s_handshake.failed_attempts;
    status->last_error = s_handshake.last_error;
    status->remaining_ms = 0U;

    uint32_t duration_ms = 0U;
    switch (s_handshake.state) {
    case WEB_OTA_HANDSHAKE_WAITING_FOR_DISPLAY:
        duration_ms = WEB_OTA_HANDSHAKE_WINDOW_MS;
        break;
    case WEB_OTA_HANDSHAKE_DISPLAY_READY:
        duration_ms = WEB_OTA_PIN_ENTRY_WINDOW_MS;
        break;
    case WEB_OTA_HANDSHAKE_AUTHORIZED:
        duration_ms = WEB_OTA_AUTH_WINDOW_MS;
        break;
    case WEB_OTA_HANDSHAKE_LOCKED:
        duration_ms = WEB_OTA_PIN_LOCKOUT_MS;
        break;
    default:
        break;
    }

    if (duration_ms > 0U) {
        const uint32_t elapsed =
            ota_ticks_to_ms(now - s_handshake.state_started);
        status->remaining_ms = elapsed < duration_ms
                                   ? duration_ms - elapsed : 0U;
    }
}

static void ota_progress_publish(web_ota_progress_state_t state,
                                 size_t bytes_written,
                                 size_t total_bytes,
                                 esp_err_t last_error)
{
    unsigned percent = 0U;
    if (total_bytes > 0U) {
        const uint64_t scaled =
            ((uint64_t)bytes_written * 100ULL) / (uint64_t)total_bytes;
        percent = (unsigned)(scaled > 100ULL ? 100ULL : scaled);
    }

    portENTER_CRITICAL(&s_transfer_state_lock);
    s_ota_progress.state = state;
    s_ota_progress.bytes_written = bytes_written;
    s_ota_progress.total_bytes = total_bytes;
    s_ota_progress.percent = percent;
    s_ota_progress.last_error = last_error;
    portEXIT_CRITICAL(&s_transfer_state_lock);
}

esp_err_t web_ota_get_progress(web_ota_progress_t *progress)
{
    if (progress == NULL) return ESP_ERR_INVALID_ARG;

    portENTER_CRITICAL(&s_transfer_state_lock);
    *progress = s_ota_progress;
    portEXIT_CRITICAL(&s_transfer_state_lock);
    return ESP_OK;
}

esp_err_t web_ota_handshake_request(char *id, size_t id_capacity)
{
    if (id == NULL || id_capacity < WEB_OTA_HANDSHAKE_ID_LENGTH + 1U) {
        return ESP_ERR_INVALID_ARG;
    }

    static const char hex[] = "0123456789abcdef";
    uint8_t random_bytes[16];
    char token[WEB_OTA_HANDSHAKE_ID_LENGTH + 1U];
    esp_fill_random(random_bytes, sizeof(random_bytes));
    for (size_t i = 0U; i < sizeof(random_bytes); ++i) {
        token[i * 2U] = hex[random_bytes[i] >> 4];
        token[i * 2U + 1U] = hex[random_bytes[i] & 0x0FU];
    }
    token[WEB_OTA_HANDSHAKE_ID_LENGTH] = '\0';

    const TickType_t now = xTaskGetTickCount();
    portENTER_CRITICAL(&s_handshake_state_lock);
    ota_handshake_refresh_locked(now);

    if (s_handshake.state == WEB_OTA_HANDSHAKE_LOCKED ||
        s_handshake.state == WEB_OTA_HANDSHAKE_WAITING_FOR_DISPLAY ||
        s_handshake.state == WEB_OTA_HANDSHAKE_DISPLAY_READY ||
        s_handshake.state == WEB_OTA_HANDSHAKE_AUTHORIZED ||
        s_handshake.state == WEB_OTA_HANDSHAKE_UPLOADING) {
        portEXIT_CRITICAL(&s_handshake_state_lock);
        memset(random_bytes, 0, sizeof(random_bytes));
        memset(token, 0, sizeof(token));
        return ESP_ERR_INVALID_STATE;
    }

    memcpy(s_handshake.id, token, sizeof(token));
    s_handshake.state = WEB_OTA_HANDSHAKE_WAITING_FOR_DISPLAY;
    s_handshake.state_started = now;
    s_handshake.last_error = ESP_OK;
    memcpy(id, token, sizeof(token));
    portEXIT_CRITICAL(&s_handshake_state_lock);

    memset(random_bytes, 0, sizeof(random_bytes));
    memset(token, 0, sizeof(token));
    ESP_LOGI(TAG, "Local OTA handshake request created; waiting for display approval");
    return ESP_OK;
}

esp_err_t web_ota_handshake_get_status(web_ota_handshake_status_t *status)
{
    if (status == NULL) return ESP_ERR_INVALID_ARG;
    const TickType_t now = xTaskGetTickCount();

    portENTER_CRITICAL(&s_handshake_state_lock);
    ota_handshake_refresh_locked(now);
    ota_handshake_snapshot_locked(status, now);
    portEXIT_CRITICAL(&s_handshake_state_lock);
    return ESP_OK;
}

esp_err_t web_ota_handshake_get_status_for_id(
    const char *id, web_ota_handshake_status_t *status)
{
    if (id == NULL || status == NULL ||
        strnlen(id, WEB_OTA_HANDSHAKE_ID_LENGTH + 1U) !=
            WEB_OTA_HANDSHAKE_ID_LENGTH) {
        return ESP_ERR_INVALID_ARG;
    }

    const TickType_t now = xTaskGetTickCount();
    portENTER_CRITICAL(&s_handshake_state_lock);
    ota_handshake_refresh_locked(now);
    if (s_handshake.id[0] == '\0' || strcmp(id, s_handshake.id) != 0) {
        portEXIT_CRITICAL(&s_handshake_state_lock);
        return ESP_ERR_NOT_FOUND;
    }
    ota_handshake_snapshot_locked(status, now);
    portEXIT_CRITICAL(&s_handshake_state_lock);
    return ESP_OK;
}

esp_err_t web_ota_handshake_claim_display(void)
{
    const TickType_t now = xTaskGetTickCount();
    portENTER_CRITICAL(&s_handshake_state_lock);
    ota_handshake_refresh_locked(now);

    if (s_handshake.state != WEB_OTA_HANDSHAKE_WAITING_FOR_DISPLAY) {
        const web_ota_handshake_state_t state = s_handshake.state;
        portEXIT_CRITICAL(&s_handshake_state_lock);
        return state == WEB_OTA_HANDSHAKE_EXPIRED
                   ? ESP_ERR_TIMEOUT : ESP_ERR_NOT_FOUND;
    }

    s_handshake.state = WEB_OTA_HANDSHAKE_DISPLAY_READY;
    s_handshake.state_started = now;
    s_handshake.last_error = ESP_OK;
    portEXIT_CRITICAL(&s_handshake_state_lock);
    ESP_LOGI(TAG, "Firmware display claimed the pending OTA handshake");
    return ESP_OK;
}

esp_err_t web_ota_handshake_submit_pin(
    bool pin_valid, web_ota_handshake_status_t *status)
{
    const TickType_t now = xTaskGetTickCount();
    portENTER_CRITICAL(&s_handshake_state_lock);
    ota_handshake_refresh_locked(now);

    if (s_handshake.state != WEB_OTA_HANDSHAKE_DISPLAY_READY) {
        portEXIT_CRITICAL(&s_handshake_state_lock);
        return ESP_ERR_INVALID_STATE;
    }

    if (pin_valid) {
        s_handshake.failed_attempts = 0U;
        s_handshake.state = WEB_OTA_HANDSHAKE_AUTHORIZED;
        s_handshake.state_started = now;
        s_handshake.last_error = ESP_OK;
    } else {
        ++s_handshake.failed_attempts;
        s_handshake.last_error = ESP_ERR_INVALID_ARG;
        if (s_handshake.failed_attempts >= WEB_OTA_PIN_MAX_ATTEMPTS) {
            s_handshake.state = WEB_OTA_HANDSHAKE_LOCKED;
            s_handshake.state_started = now;
        }
    }

    if (status != NULL) ota_handshake_snapshot_locked(status, now);
    const web_ota_handshake_state_t state = s_handshake.state;
    portEXIT_CRITICAL(&s_handshake_state_lock);

    if (pin_valid && state == WEB_OTA_HANDSHAKE_AUTHORIZED) {
        ESP_LOGI(TAG, "Local OTA PIN accepted; browser upload is authorized");
    } else if (!pin_valid) {
        ESP_LOGW(TAG, "Local OTA PIN rejected (attempt %u/%u)",
                 status != NULL ? status->failed_attempts : 0U,
                 WEB_OTA_PIN_MAX_ATTEMPTS);
    }
    return ESP_OK;
}

esp_err_t web_ota_handshake_begin_upload(const char *id)
{
    if (id == NULL ||
        strnlen(id, WEB_OTA_HANDSHAKE_ID_LENGTH + 1U) !=
            WEB_OTA_HANDSHAKE_ID_LENGTH) {
        return ESP_ERR_INVALID_ARG;
    }

    const TickType_t now = xTaskGetTickCount();
    portENTER_CRITICAL(&s_handshake_state_lock);
    ota_handshake_refresh_locked(now);
    if (s_handshake.state != WEB_OTA_HANDSHAKE_AUTHORIZED ||
        strcmp(id, s_handshake.id) != 0) {
        portEXIT_CRITICAL(&s_handshake_state_lock);
        return ESP_ERR_INVALID_STATE;
    }

    s_handshake.state = WEB_OTA_HANDSHAKE_UPLOADING;
    s_handshake.state_started = now;
    s_handshake.last_error = ESP_OK;
    portEXIT_CRITICAL(&s_handshake_state_lock);
    ESP_LOGI(TAG, "Approved OTA handshake consumed by firmware upload");
    return ESP_OK;
}

void web_ota_handshake_finish_upload(bool success)
{
    if (success) return;

    portENTER_CRITICAL(&s_handshake_state_lock);
    if (s_handshake.state == WEB_OTA_HANDSHAKE_UPLOADING ||
        s_handshake.state == WEB_OTA_HANDSHAKE_AUTHORIZED) {
        s_handshake.state = WEB_OTA_HANDSHAKE_FAILED;
        s_handshake.last_error = ESP_FAIL;
    }
    portEXIT_CRITICAL(&s_handshake_state_lock);
}

void web_ota_handshake_cancel(void)
{
    portENTER_CRITICAL(&s_handshake_state_lock);
    if (s_handshake.state == WEB_OTA_HANDSHAKE_DISPLAY_READY) {
        s_handshake.state = WEB_OTA_HANDSHAKE_CANCELLED;
        s_handshake.last_error = ESP_ERR_INVALID_STATE;
    }
    portEXIT_CRITICAL(&s_handshake_state_lock);
}

static size_t ota_ring_available_locked(const ota_transfer_context_t *transfer)
{
    if (transfer->write_offset >= transfer->read_offset) {
        return transfer->write_offset - transfer->read_offset;
    }
    return transfer->ring_size - transfer->read_offset + transfer->write_offset;
}

/*
 * Keep one byte empty to distinguish a full ring from an empty ring. The
 * returned region is contiguous, so httpd_req_recv() can write straight into
 * PSRAM without a second network-to-ring copy.
 */
static size_t ota_ring_contiguous_free_locked(
    const ota_transfer_context_t *transfer)
{
    if (transfer->write_offset >= transfer->read_offset) {
        size_t contiguous = transfer->ring_size - transfer->write_offset;
        if (transfer->read_offset == 0U && contiguous > 0U) {
            --contiguous;
        }
        return contiguous;
    }
    return transfer->read_offset - transfer->write_offset - 1U;
}

static void ota_writer_task(void *argument)
{
    ota_transfer_context_t *transfer = (ota_transfer_context_t *)argument;

    for (;;) {
        size_t read_offset;
        size_t available;
        bool input_finished;
        bool cancelled;
        esp_err_t writer_error;

        portENTER_CRITICAL(&s_transfer_state_lock);
        read_offset = transfer->read_offset;
        available = ota_ring_available_locked(transfer);
        input_finished = transfer->input_finished;
        cancelled = transfer->cancelled;
        writer_error = transfer->writer_error;
        portEXIT_CRITICAL(&s_transfer_state_lock);

        if (cancelled || writer_error != ESP_OK) {
            break;
        }

        if (available == 0U) {
            if (input_finished) {
                break;
            }
            (void)ulTaskNotifyTake(pdTRUE,
                                   pdMS_TO_TICKS(WEB_OTA_BUFFER_WAIT_MS));
            continue;
        }

        const size_t chunk_bytes = available < WEB_OTA_CHUNK_BYTES
            ? available : WEB_OTA_CHUNK_BYTES;
        const size_t first_part = (chunk_bytes < transfer->ring_size - read_offset)
            ? chunk_bytes : transfer->ring_size - read_offset;

        /*
         * Copy out of PSRAM before the flash operation. The read index is not
         * advanced until the copy completes, so the producer cannot overwrite
         * this region while memcpy() is in progress.
         */
        memcpy(transfer->internal_staging,
               transfer->psram_ring + read_offset,
               first_part);
        if (chunk_bytes > first_part) {
            memcpy(transfer->internal_staging + first_part,
                   transfer->psram_ring,
                   chunk_bytes - first_part);
        }

        portENTER_CRITICAL(&s_transfer_state_lock);
        transfer->read_offset =
            (read_offset + chunk_bytes) % transfer->ring_size;
        portEXIT_CRITICAL(&s_transfer_state_lock);
        xTaskNotifyGive(transfer->producer_task);

        const esp_err_t write_error = esp_ota_write(
            transfer->ota_handle, transfer->internal_staging, chunk_bytes);
        if (write_error != ESP_OK) {
            portENTER_CRITICAL(&s_transfer_state_lock);
            transfer->writer_error = write_error;
            portEXIT_CRITICAL(&s_transfer_state_lock);
            xTaskNotifyGive(transfer->producer_task);
            break;
        }

        size_t written_total;
        portENTER_CRITICAL(&s_transfer_state_lock);
        transfer->bytes_written += chunk_bytes;
        written_total = transfer->bytes_written;
        portEXIT_CRITICAL(&s_transfer_state_lock);

        /* Count only bytes successfully committed by esp_ota_write(). */
        ota_progress_publish(WEB_OTA_PROGRESS_WRITING,
                             written_total, transfer->total_bytes, ESP_OK);

        if ((written_total % (512U * 1024U)) < chunk_bytes) {
            ESP_LOGI(TAG, "OTA flash write: %u bytes committed",
                     (unsigned)written_total);
        }
    }

    /*
     * Publish completion only after the worker has finished using the transfer
     * context. Keep the task suspended (rather than self-deleting) until the
     * HTTP producer reaps it; this keeps its handle valid while the producer
     * signals cancellation or input completion.
     */
    TaskHandle_t producer_task = transfer->producer_task;
    portENTER_CRITICAL(&s_transfer_state_lock);
    transfer->writer_finished = true;
    portEXIT_CRITICAL(&s_transfer_state_lock);
    xTaskNotifyGive(producer_task);
    vTaskSuspend(NULL);
}

static esp_err_t ota_transfer_receive(httpd_req_t *request,
                                      ota_transfer_context_t *transfer,
                                      size_t *received_out)
{
    size_t received_total = 0U;
    unsigned timeout_retries = 0U;
    esp_err_t transfer_error = ESP_OK;

    while (received_total < request->content_len) {
        size_t write_offset;
        size_t contiguous_free;
        bool writer_finished;
        esp_err_t writer_error;

        portENTER_CRITICAL(&s_transfer_state_lock);
        write_offset = transfer->write_offset;
        contiguous_free = ota_ring_contiguous_free_locked(transfer);
        writer_finished = transfer->writer_finished;
        writer_error = transfer->writer_error;
        portEXIT_CRITICAL(&s_transfer_state_lock);

        if (writer_error != ESP_OK) {
            transfer_error = writer_error;
            break;
        }
        if (writer_finished) {
            transfer_error = ESP_FAIL;
            break;
        }

        if (contiguous_free == 0U) {
            (void)ulTaskNotifyTake(pdTRUE,
                                   pdMS_TO_TICKS(WEB_OTA_BUFFER_WAIT_MS));
            continue;
        }

        size_t requested = contiguous_free < WEB_OTA_CHUNK_BYTES
            ? contiguous_free : WEB_OTA_CHUNK_BYTES;
        const size_t remaining = request->content_len - received_total;
        if (requested > remaining) {
            requested = remaining;
        }

        /*
         * Socket receive is CPU-copy based, not a DMA transfer. Writing
         * directly to the PSRAM ring avoids using the SRAM staging buffer
         * twice; only the writer task reads this data back into internal RAM.
         */
        const int received = httpd_req_recv(
            request, (char *)(transfer->psram_ring + write_offset), requested);

        if (received == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeout_retries <= WEB_OTA_RECV_TIMEOUT_RETRIES) {
                continue;
            }
            transfer_error = ESP_ERR_TIMEOUT;
            break;
        }
        if (received <= 0) {
            transfer_error = ESP_FAIL;
            break;
        }

        timeout_retries = 0U;
        portENTER_CRITICAL(&s_transfer_state_lock);
        transfer->write_offset =
            (write_offset + (size_t)received) % transfer->ring_size;
        portEXIT_CRITICAL(&s_transfer_state_lock);

        received_total += (size_t)received;
        xTaskNotifyGive(transfer->writer_task);
    }

    bool writer_already_finished;
    portENTER_CRITICAL(&s_transfer_state_lock);
    if (transfer_error != ESP_OK) {
        transfer->cancelled = true;
    }
    transfer->input_finished = true;
    writer_already_finished = transfer->writer_finished;
    portEXIT_CRITICAL(&s_transfer_state_lock);
    if (!writer_already_finished) {
        xTaskNotifyGive(transfer->writer_task);
    }

    /* Do not abort or free either buffer while the writer can still use it. */
    for (;;) {
        bool writer_finished;
        portENTER_CRITICAL(&s_transfer_state_lock);
        writer_finished = transfer->writer_finished;
        portEXIT_CRITICAL(&s_transfer_state_lock);
        if (writer_finished) {
            break;
        }
        (void)ulTaskNotifyTake(pdTRUE,
                               pdMS_TO_TICKS(WEB_OTA_BUFFER_WAIT_MS));
    }

    /* The suspended worker no longer accesses the context or either buffer. */
    vTaskDelete(transfer->writer_task);

    portENTER_CRITICAL(&s_transfer_state_lock);
    const esp_err_t writer_error = transfer->writer_error;
    const size_t written_total = transfer->bytes_written;
    portEXIT_CRITICAL(&s_transfer_state_lock);

    if (transfer_error == ESP_OK && writer_error != ESP_OK) {
        transfer_error = writer_error;
    }
    if (transfer_error == ESP_OK &&
        (received_total != request->content_len ||
         written_total != request->content_len)) {
        transfer_error = ESP_FAIL;
    }

    *received_out = received_total;
    return transfer_error;
}

static esp_err_t send_json_error(httpd_req_t *request,
                                 const char *status,
                                 const char *reason)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");

    char response[128];
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":false,\"error\":\"%s\"}", reason);
    (void)httpd_resp_sendstr(request, response);

    /* Close the connection: early upload rejection may leave a request body unread. */
    return ESP_FAIL;
}

static const char *ota_state_name(esp_ota_img_states_t state)
{
    switch (state) {
    case ESP_OTA_IMG_NEW: return "new";
    case ESP_OTA_IMG_PENDING_VERIFY: return "pending_verify";
    case ESP_OTA_IMG_VALID: return "valid";
    case ESP_OTA_IMG_INVALID: return "invalid";
    case ESP_OTA_IMG_ABORTED: return "aborted";
    case ESP_OTA_IMG_UNDEFINED:
    default: return "undefined";
    }
}

static esp_err_t ota_status_handler(httpd_req_t *request)
{
    if (web_auth_require_admin_session(request) != ESP_OK) {
        return ESP_OK;
    }

    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    if (running == NULL) {
        return send_json_error(request, "503 Service Unavailable",
                               "running_partition_unavailable");
    }

    const esp_app_desc_t *app = esp_app_get_description();
    esp_ota_img_states_t ota_state = ESP_OTA_IMG_UNDEFINED;
    const bool rollback_pending =
        esp_ota_get_state_partition(running, &ota_state) == ESP_OK &&
        ota_state == ESP_OTA_IMG_PENDING_VERIFY;

#if CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
    const bool rollback_enabled = true;
#else
    const bool rollback_enabled = false;
#endif

    char response[512];
    const int length = snprintf(
        response, sizeof(response),
        "{\"ok\":true,\"project_name\":\"%.*s\",\"running_version\":\"%.*s\","
        "\"idf_version\":\"%.*s\",\"running_partition\":\"%s\","
        "\"next_partition\":\"%s\",\"max_image_bytes\":%lu,"
        "\"rollback_enabled\":%s,\"rollback_pending\":%s,"
        "\"rollback_state\":\"%s\"}",
        (int)sizeof(app->project_name), app->project_name,
        (int)sizeof(app->version), app->version,
        (int)sizeof(app->idf_ver), app->idf_ver,
        running->label,
        next != NULL ? next->label : "",
        (unsigned long)(next != NULL ? next->size : 0U),
        rollback_enabled ? "true" : "false",
        rollback_pending ? "true" : "false",
        ota_state_name(ota_state));

    if (length < 0 || (size_t)length >= sizeof(response)) {
        return send_json_error(request, "500 Internal Server Error",
                               "status_format_failed");
    }

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    return httpd_resp_send(request, response, (ssize_t)length);
}

static const char *ota_handshake_state_name(web_ota_handshake_state_t state)
{
    switch (state) {
    case WEB_OTA_HANDSHAKE_WAITING_FOR_DISPLAY: return "waiting_for_display";
    case WEB_OTA_HANDSHAKE_DISPLAY_READY: return "display_ready";
    case WEB_OTA_HANDSHAKE_AUTHORIZED: return "authorized";
    case WEB_OTA_HANDSHAKE_UPLOADING: return "uploading";
    case WEB_OTA_HANDSHAKE_EXPIRED: return "expired";
    case WEB_OTA_HANDSHAKE_LOCKED: return "locked";
    case WEB_OTA_HANDSHAKE_CANCELLED: return "cancelled";
    case WEB_OTA_HANDSHAKE_FAILED: return "failed";
    case WEB_OTA_HANDSHAKE_IDLE:
    default: return "idle";
    }
}

static esp_err_t ota_handshake_request_handler(httpd_req_t *request)
{
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;
    if (!web_auth_origin_is_same_site(request)) {
        return send_json_error(request, "403 Forbidden", "origin_rejected");
    }
    if (request->content_len != 0U) {
        return send_json_error(request, "400 Bad Request", "empty_request_body_required");
    }

    char id[WEB_OTA_HANDSHAKE_ID_LENGTH + 1U] = {0};
    const esp_err_t error = web_ota_handshake_request(id, sizeof(id));
    if (error != ESP_OK) {
        web_ota_handshake_status_t status = {0};
        (void)web_ota_handshake_get_status(&status);
        if (status.state == WEB_OTA_HANDSHAKE_LOCKED) {
            return send_json_error(request, "429 Too Many Requests",
                                   "ota_pin_temporarily_locked");
        }
        return send_json_error(request, "409 Conflict",
                               "ota_handshake_already_active");
    }

    char response[128];
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":true,\"handshake_id\":\"%s\","
                   "\"state\":\"waiting_for_display\",\"timeout_ms\":%u}",
                   id, WEB_OTA_HANDSHAKE_WINDOW_MS);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    return httpd_resp_sendstr(request, response);
}

static esp_err_t ota_handshake_status_handler(httpd_req_t *request)
{
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;

    char query[96] = {0};
    char id[WEB_OTA_HANDSHAKE_ID_LENGTH + 1U] = {0};
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "id", id, sizeof(id)) != ESP_OK) {
        return send_json_error(request, "400 Bad Request",
                               "ota_handshake_id_required");
    }

    web_ota_handshake_status_t status = {0};
    if (web_ota_handshake_get_status_for_id(id, &status) != ESP_OK) {
        return send_json_error(request, "404 Not Found",
                               "ota_handshake_not_found");
    }

    char response[192];
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":true,\"state\":\"%s\","
                   "\"failed_attempts\":%u,\"remaining_ms\":%lu,"
                   "\"max_attempts\":%u}",
                   ota_handshake_state_name(status.state),
                   status.failed_attempts,
                   (unsigned long)status.remaining_ms,
                   WEB_OTA_PIN_MAX_ATTEMPTS);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    return httpd_resp_sendstr(request, response);
}

static esp_err_t ota_update_handler(httpd_req_t *request)
{
    if (web_auth_require_admin_session(request) != ESP_OK) {
        return ESP_FAIL;
    }
    if (!web_auth_origin_is_same_site(request)) {
        return send_json_error(request, "403 Forbidden", "origin_rejected");
    }

    char content_type[64] = {0};
    if (httpd_req_get_hdr_value_str(request, "Content-Type",
                                    content_type, sizeof(content_type)) != ESP_OK ||
        strncmp(content_type, "application/octet-stream",
                sizeof("application/octet-stream") - 1U) != 0 ||
        (content_type[sizeof("application/octet-stream") - 1U] != '\0' &&
         content_type[sizeof("application/octet-stream") - 1U] != ';')) {
        return send_json_error(request, "415 Unsupported Media Type",
                               "application_octet_stream_required");
    }

    if (request->content_len == 0U) {
        return send_json_error(request, "400 Bad Request", "empty_firmware_image");
    }

    char handshake_id[WEB_OTA_HANDSHAKE_ID_LENGTH + 1U] = {0};
    if (httpd_req_get_hdr_value_str(request, "X-OTA-Handshake",
                                    handshake_id, sizeof(handshake_id)) != ESP_OK ||
        strnlen(handshake_id, sizeof(handshake_id)) !=
            WEB_OTA_HANDSHAKE_ID_LENGTH) {
        return send_json_error(request, "403 Forbidden",
                               "approved_ota_handshake_required");
    }

    if (s_update_mutex == NULL ||
        xSemaphoreTake(s_update_mutex, 0) != pdTRUE) {
        return send_json_error(request, "409 Conflict", "update_already_in_progress");
    }

    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    if (target == NULL) {
        ota_progress_publish(WEB_OTA_PROGRESS_FAILED, 0U,
                             request->content_len, ESP_ERR_NOT_FOUND);
        web_ota_handshake_finish_upload(false);
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "503 Service Unavailable",
                               "ota_partition_unavailable");
    }
    if (request->content_len > target->size) {
        ota_progress_publish(WEB_OTA_PROGRESS_FAILED, 0U,
                             request->content_len, ESP_ERR_INVALID_SIZE);
        web_ota_handshake_finish_upload(false);
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "413 Payload Too Large",
                               "firmware_exceeds_ota_slot");
    }

    esp_err_t error = web_ota_handshake_begin_upload(handshake_id);
    if (error != ESP_OK) {
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "403 Forbidden",
                               "ota_handshake_not_authorized_or_expired");
    }

    ota_transfer_context_t transfer = {0};
    transfer.ring_size = WEB_OTA_PSRAM_RING_BYTES;
    transfer.total_bytes = request->content_len;
    transfer.producer_task = xTaskGetCurrentTaskHandle();

    ota_progress_publish(WEB_OTA_PROGRESS_WRITING, 0U,
                         transfer.total_bytes, ESP_OK);

    transfer.psram_ring = (uint8_t *)heap_caps_malloc(
        WEB_OTA_PSRAM_RING_BYTES,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    transfer.internal_staging = (uint8_t *)heap_caps_malloc(
        WEB_OTA_CHUNK_BYTES,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

    if (transfer.psram_ring == NULL || transfer.internal_staging == NULL) {
        const bool psram_buffer_ready = transfer.psram_ring != NULL;
        const bool internal_buffer_ready = transfer.internal_staging != NULL;
        ESP_LOGE(TAG,
                 "OTA buffers unavailable (PSRAM ring=%s, internal staging=%s; "
                 "PSRAM largest=%u, internal largest=%u)",
                 transfer.psram_ring != NULL ? "ready" : "failed",
                 transfer.internal_staging != NULL ? "ready" : "failed",
                 (unsigned)heap_caps_get_largest_free_block(
                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT),
                 (unsigned)heap_caps_get_largest_free_block(
                     MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        heap_caps_free(transfer.psram_ring);
        heap_caps_free(transfer.internal_staging);
        ota_progress_publish(WEB_OTA_PROGRESS_FAILED, 0U,
                             transfer.total_bytes, ESP_ERR_NO_MEM);
        web_ota_handshake_finish_upload(false);
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "503 Service Unavailable",
                               !psram_buffer_ready
                                   ? "insufficient_psram_memory"
                                   : (!internal_buffer_ready
                                       ? "insufficient_internal_memory"
                                       : "ota_buffer_allocation_failed"));
    }

    esp_ota_handle_t ota_handle = 0U;
    error = esp_ota_begin(target, request->content_len, &ota_handle);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin(%s, %u bytes) failed: %s",
                 target->label, (unsigned)request->content_len,
                 esp_err_to_name(error));
        heap_caps_free(transfer.psram_ring);
        heap_caps_free(transfer.internal_staging);
        ota_progress_publish(WEB_OTA_PROGRESS_FAILED, 0U,
                             transfer.total_bytes, error);
        web_ota_handshake_finish_upload(false);
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "500 Internal Server Error",
                               "ota_begin_failed");
    }

    transfer.ota_handle = ota_handle;
    const BaseType_t writer_created = xTaskCreatePinnedToCore(
        ota_writer_task,
        "ota_writer",
        WEB_OTA_WRITER_TASK_STACK,
        &transfer,
        WEB_OTA_WRITER_TASK_PRIORITY,
        &transfer.writer_task,
        WEB_OTA_WRITER_CORE);
    if (writer_created != pdPASS) {
        ESP_LOGE(TAG, "Could not create the internal-RAM OTA writer task");
        (void)esp_ota_abort(ota_handle);
        heap_caps_free(transfer.psram_ring);
        heap_caps_free(transfer.internal_staging);
        ota_progress_publish(WEB_OTA_PROGRESS_FAILED, 0U,
                             transfer.total_bytes, ESP_ERR_NO_MEM);
        web_ota_handshake_finish_upload(false);
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "503 Service Unavailable",
                               "ota_writer_task_unavailable");
    }

    ESP_LOGI(TAG,
             "OTA transfer started: %s, %u bytes, PSRAM ring=%u bytes, "
             "internal staging=%u bytes",
             target->label,
             (unsigned)request->content_len,
             (unsigned)WEB_OTA_PSRAM_RING_BYTES,
             (unsigned)WEB_OTA_CHUNK_BYTES);

    size_t received_total = 0U;
    error = ota_transfer_receive(request, &transfer, &received_total);

    size_t written_total;
    portENTER_CRITICAL(&s_transfer_state_lock);
    written_total = transfer.bytes_written;
    portEXIT_CRITICAL(&s_transfer_state_lock);

    if (error != ESP_OK ||
        received_total != request->content_len ||
        written_total != request->content_len) {
        ESP_LOGE(TAG,
                 "Firmware transfer stopped: received=%u/%u written=%u/%u: %s",
                 (unsigned)received_total,
                 (unsigned)request->content_len,
                 (unsigned)written_total,
                 (unsigned)request->content_len,
                 esp_err_to_name(error));
        (void)esp_ota_abort(ota_handle);
        heap_caps_free(transfer.psram_ring);
        heap_caps_free(transfer.internal_staging);
        ota_progress_publish(WEB_OTA_PROGRESS_FAILED, written_total,
                             transfer.total_bytes,
                             error != ESP_OK ? error : ESP_FAIL);
        web_ota_handshake_finish_upload(false);
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "400 Bad Request",
                               "firmware_upload_incomplete");
    }

    /* The worker has stopped; the PSRAM and SRAM buffers are no longer live. */
    heap_caps_free(transfer.psram_ring);
    heap_caps_free(transfer.internal_staging);

    ota_progress_publish(WEB_OTA_PROGRESS_VALIDATING,
                         written_total, transfer.total_bytes, ESP_OK);
    error = esp_ota_end(ota_handle);
    ota_handle = 0U; /* esp_ota_end() releases the handle on both success and failure. */
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Firmware image validation failed: %s", esp_err_to_name(error));
        ota_progress_publish(WEB_OTA_PROGRESS_FAILED, written_total,
                             transfer.total_bytes, error);
        web_ota_handshake_finish_upload(false);
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "400 Bad Request",
                               "firmware_image_invalid");
    }

    esp_app_desc_t candidate = {0};
    error = esp_ota_get_partition_description(target, &candidate);
    const esp_app_desc_t *running_app = esp_app_get_description();
    if (error != ESP_OK ||
        strncmp(candidate.project_name, running_app->project_name,
                sizeof(candidate.project_name)) != 0) {
        ESP_LOGE(TAG, "Firmware project mismatch (candidate='%.*s', running='%.*s')",
                 (int)sizeof(candidate.project_name), candidate.project_name,
                 (int)sizeof(running_app->project_name), running_app->project_name);
        (void)xSemaphoreGive(s_update_mutex);
        ota_progress_publish(WEB_OTA_PROGRESS_FAILED, written_total,
                             transfer.total_bytes,
                             error != ESP_OK ? error : ESP_FAIL);
        web_ota_handshake_finish_upload(false);
        return send_json_error(request, "400 Bad Request",
                               "firmware_project_mismatch");
    }

    error = esp_ota_set_boot_partition(target);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not select OTA partition '%s': %s",
                 target->label, esp_err_to_name(error));
        ota_progress_publish(WEB_OTA_PROGRESS_FAILED, written_total,
                             transfer.total_bytes, error);
        web_ota_handshake_finish_upload(false);
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "500 Internal Server Error",
                               "ota_boot_partition_selection_failed");
    }

    ota_progress_publish(WEB_OTA_PROGRESS_RESTARTING,
                         written_total, transfer.total_bytes, ESP_OK);

    char response[192];
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":true,\"status\":\"verified\",\"new_version\":\"%.*s\","
                   "\"next_boot_partition\":\"%s\",\"restarting\":true}",
                   (int)sizeof(candidate.version), candidate.version,
                   target->label);

    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    (void)httpd_resp_sendstr(request, response);

    ESP_LOGW(TAG, "Firmware %.*s validated; next boot will use %s",
             (int)sizeof(candidate.version), candidate.version, target->label);

    /*
     * Keep the update mutex held until reset. Releasing it before the restart
     * delay would permit a second upload to race the already-selected boot slot.
     */
    vTaskDelay(pdMS_TO_TICKS(WEB_OTA_RESTART_DELAY_MS));
    esp_restart();
    return ESP_OK;
}

esp_err_t web_ota_register_handlers(httpd_handle_t server)
{
    if (server == NULL) return ESP_ERR_INVALID_ARG;

    if (s_update_mutex == NULL) {
        s_update_mutex = xSemaphoreCreateMutex();
        if (s_update_mutex == NULL) return ESP_ERR_NO_MEM;
    }

    static const httpd_uri_t status_uri = {
        .uri = WEB_OTA_STATUS_URI,
        .method = HTTP_GET,
        .handler = ota_status_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t handshake_request_uri = {
        .uri = WEB_OTA_HANDSHAKE_REQUEST_URI,
        .method = HTTP_POST,
        .handler = ota_handshake_request_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t handshake_status_uri = {
        .uri = WEB_OTA_HANDSHAKE_STATUS_URI,
        .method = HTTP_GET,
        .handler = ota_handshake_status_handler,
        .user_ctx = NULL,
    };
    static const httpd_uri_t update_uri = {
        .uri = WEB_OTA_UPDATE_URI,
        .method = HTTP_POST,
        .handler = ota_update_handler,
        .user_ctx = NULL,
    };

    esp_err_t error = httpd_register_uri_handler(server, &status_uri);
    if (error == ESP_OK) {
        error = httpd_register_uri_handler(server, &handshake_request_uri);
    }
    if (error == ESP_OK) {
        error = httpd_register_uri_handler(server, &handshake_status_uri);
    }
    if (error == ESP_OK) {
        error = httpd_register_uri_handler(server, &update_uri);
    }
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not register OTA HTTP endpoints: %s",
                 esp_err_to_name(error));
    }
    return error;
}

static void startup_report(uint32_t ready_bit, bool ready, const char *label)
{
    EventGroupHandle_t events = s_startup_events;
    if (events == NULL) return;

    if (ready) {
        ESP_LOGI(TAG, "OTA first-boot check: %s ready", label);
        (void)xEventGroupSetBits(events, ready_bit);
    } else {
        ESP_LOGE(TAG, "OTA first-boot check: %s failed", label);
        (void)xEventGroupSetBits(events, WEB_OTA_BOOT_FAILED);
    }
}

void web_ota_startup_report_storage_ready(bool ready)
{
    startup_report(WEB_OTA_BOOT_STORAGE_READY, ready, "internal storage");
}

void web_ota_startup_report_core0_ready(bool ready)
{
    startup_report(WEB_OTA_BOOT_CORE0_READY, ready, "Core 0 services");
}

void web_ota_startup_report_ui_ready(bool ready)
{
    startup_report(WEB_OTA_BOOT_UI_READY, ready, "Core 1 UI");
}

static void rollback_pending_application(const char *reason)
{
    ESP_LOGE(TAG, "OTA first-boot validation failed (%s); reverting to previous firmware",
             reason);
    const esp_err_t error = esp_ota_mark_app_invalid_rollback_and_reboot();
    ESP_LOGE(TAG, "Rollback request returned unexpectedly: %s",
             esp_err_to_name(error));
    esp_restart();
}

static void startup_monitor_task(void *argument)
{
    (void)argument;
    const TickType_t started = xTaskGetTickCount();
    const TickType_t timeout = pdMS_TO_TICKS(WEB_OTA_STARTUP_TIMEOUT_MS);
    const TickType_t poll = pdMS_TO_TICKS(WEB_OTA_STARTUP_POLL_MS);

    for (;;) {
        const EventBits_t bits = xEventGroupGetBits(s_startup_events);
        if ((bits & WEB_OTA_BOOT_FAILED) != 0U) {
            rollback_pending_application("a required startup service reported failure");
        }

        if ((bits & WEB_OTA_BOOT_ALL_READY) == WEB_OTA_BOOT_ALL_READY) {
            web_server_status_t server_status = {0};
            if (web_server_get_status(&server_status) == ESP_OK &&
                server_status.state == WEB_SERVER_STATE_RUNNING) {
                const esp_err_t error = esp_ota_mark_app_valid_cancel_rollback();
                if (error == ESP_OK) {
                    ESP_LOGI(TAG,
                             "OTA first-boot validation passed: storage, Core 0, Core 1, and HTTP server are ready");
                    vTaskDelete(NULL);
                    return;
                }
                rollback_pending_application(esp_err_to_name(error));
            }
        }

        if ((xTaskGetTickCount() - started) >= timeout) {
            rollback_pending_application("startup services or HTTP listener did not become ready");
        }
        vTaskDelay(poll > 0 ? poll : 1U);
    }
}

esp_err_t web_ota_startup_monitor_start(void)
{
#if CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running == NULL) return ESP_ERR_NOT_FOUND;

    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    const esp_err_t state_error = esp_ota_get_state_partition(running, &state);
    if (state_error != ESP_OK || state != ESP_OTA_IMG_PENDING_VERIFY) {
        return ESP_OK;
    }

    ESP_LOGW(TAG, "New OTA image is pending first-boot validation");
    s_startup_events = xEventGroupCreate();
    if (s_startup_events == NULL) {
        rollback_pending_application("could not allocate startup validation events");
        return ESP_ERR_NO_MEM;
    }

    const BaseType_t created = xTaskCreatePinnedToCore(
        startup_monitor_task, "ota_boot_check", WEB_OTA_MONITOR_TASK_STACK,
        NULL, WEB_OTA_MONITOR_TASK_PRIORITY, NULL, tskNO_AFFINITY);
    if (created != pdPASS) {
        vEventGroupDelete(s_startup_events);
        s_startup_events = NULL;
        rollback_pending_application("could not create startup validation task");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
