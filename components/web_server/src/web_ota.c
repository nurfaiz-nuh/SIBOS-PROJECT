#include "web_ota.h"

#include <stdio.h>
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
#define WEB_OTA_UPDATE_URI             "/api/ota/update"
#define WEB_OTA_CHUNK_BYTES            4096U
#define WEB_OTA_RECV_TIMEOUT_RETRIES   60U
#define WEB_OTA_STARTUP_TIMEOUT_MS     120000U
#define WEB_OTA_STARTUP_POLL_MS        500U
#define WEB_OTA_RESTART_DELAY_MS       1500U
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

    if (s_update_mutex == NULL ||
        xSemaphoreTake(s_update_mutex, 0) != pdTRUE) {
        return send_json_error(request, "409 Conflict", "update_already_in_progress");
    }

    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    if (target == NULL) {
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "503 Service Unavailable",
                               "ota_partition_unavailable");
    }
    if (request->content_len > target->size) {
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "413 Payload Too Large",
                               "firmware_exceeds_ota_slot");
    }

    esp_ota_handle_t ota_handle = 0U;
    esp_err_t error = esp_ota_begin(target, request->content_len, &ota_handle);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin(%s, %u bytes) failed: %s",
                 target->label, (unsigned)request->content_len,
                 esp_err_to_name(error));
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "500 Internal Server Error",
                               "ota_begin_failed");
    }

    uint8_t *buffer = (uint8_t *)heap_caps_malloc(
        WEB_OTA_CHUNK_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (buffer == NULL) {
        (void)esp_ota_abort(ota_handle);
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "503 Service Unavailable",
                               "insufficient_internal_memory");
    }

    size_t received_total = 0U;
    unsigned timeout_retries = 0U;
    while (received_total < request->content_len) {
        size_t remaining = request->content_len - received_total;
        size_t requested = remaining < WEB_OTA_CHUNK_BYTES
            ? remaining : WEB_OTA_CHUNK_BYTES;

        int received = httpd_req_recv(request, (char *)buffer, requested);
        if (received == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeout_retries <= WEB_OTA_RECV_TIMEOUT_RETRIES) {
                continue;
            }
            error = ESP_ERR_TIMEOUT;
            break;
        }
        if (received <= 0) {
            error = ESP_FAIL;
            break;
        }

        timeout_retries = 0U;
        error = esp_ota_write(ota_handle, buffer, (size_t)received);
        if (error != ESP_OK) {
            break;
        }
        received_total += (size_t)received;

        if ((received_total % (512U * 1024U)) < (size_t)received) {
            ESP_LOGI(TAG, "Firmware upload: %u/%u bytes",
                     (unsigned)received_total,
                     (unsigned)request->content_len);
        }
    }

    heap_caps_free(buffer);

    if (error != ESP_OK || received_total != request->content_len) {
        ESP_LOGE(TAG, "Firmware upload stopped at %u/%u bytes: %s",
                 (unsigned)received_total,
                 (unsigned)request->content_len,
                 esp_err_to_name(error));
        (void)esp_ota_abort(ota_handle);
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "400 Bad Request",
                               "firmware_upload_incomplete");
    }

    error = esp_ota_end(ota_handle);
    ota_handle = 0U; /* esp_ota_end() releases the handle on both success and failure. */
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Firmware image validation failed: %s", esp_err_to_name(error));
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
        return send_json_error(request, "400 Bad Request",
                               "firmware_project_mismatch");
    }

    error = esp_ota_set_boot_partition(target);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Could not select OTA partition '%s': %s",
                 target->label, esp_err_to_name(error));
        (void)xSemaphoreGive(s_update_mutex);
        return send_json_error(request, "500 Internal Server Error",
                               "ota_boot_partition_selection_failed");
    }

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
    (void)xSemaphoreGive(s_update_mutex);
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
    static const httpd_uri_t update_uri = {
        .uri = WEB_OTA_UPDATE_URI,
        .method = HTTP_POST,
        .handler = ota_update_handler,
        .user_ctx = NULL,
    };

    esp_err_t error = httpd_register_uri_handler(server, &status_uri);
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
