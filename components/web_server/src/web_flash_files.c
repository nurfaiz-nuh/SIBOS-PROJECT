#include "web_flash_files.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "storage_manager.h"
#include "web_auth.h"

#define WEB_FLASH_FILE_LIST_LIMIT  STORAGE_MANAGER_ENTRY_LIMIT
#define WEB_FLASH_PREVIEW_BYTES    1024U
#define WEB_FLASH_TRANSFER_LIMIT   (8ULL * 1024ULL * 1024ULL)
#define WEB_FLASH_TRANSFER_CHUNK   1024U

static const char *TAG = "web_flash_files";

static bool flash_path_is_safe(const char *path)
{
    if (path == NULL || path[0] == '/') return false;
    const size_t length = strlen(path);
    if (length >= STORAGE_MANAGER_FLASH_PATH_MAX) return false;
    if (length == 0U) return true;

    const char *component = path;
    for (const unsigned char *cursor = (const unsigned char *)path; ; ++cursor) {
        const unsigned char value = *cursor;
        if (value == '\\' || value == ':' || value == '?' || value == '#' ||
            value == '*' || value == '"' || value == '<' || value == '>' ||
            value == '|' || (value != '\0' && value < 0x20U) || value == 0x7fU) {
            return false;
        }
        if (value == '/' || value == '\0') {
            const size_t component_length = (size_t)((const char *)cursor - component);
            if (component_length == 0U ||
                (component_length == 1U && component[0] == '.') ||
                (component_length == 2U && component[0] == '.' && component[1] == '.')) {
                return false;
            }
            if (value == '\0') break;
            component = (const char *)cursor + 1;
        }
    }
    return true;
}

static int hex_digit(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

static esp_err_t flash_path_from_query(httpd_req_t *request,
                                       char *path, size_t path_size)
{
    if (request == NULL || path == NULL || path_size < 2U) return ESP_ERR_INVALID_ARG;
    path[0] = '\0';
    char query[STORAGE_MANAGER_FLASH_PATH_MAX * 3U + 32U] = {0};
    char encoded[STORAGE_MANAGER_FLASH_PATH_MAX * 3U + 4U] = {0};
    const size_t query_length = httpd_req_get_url_query_len(request);
    if (query_length == 0U || query_length >= sizeof(query)) return ESP_ERR_NOT_FOUND;
    esp_err_t error = httpd_req_get_url_query_str(request, query, sizeof(query));
    if (error != ESP_OK) return error;
    error = httpd_query_key_value(query, "path", encoded, sizeof(encoded));
    if (error != ESP_OK) return error;

    size_t output = 0U;
    for (size_t index = 0U; encoded[index] != '\0'; ++index) {
        unsigned char value = (unsigned char)encoded[index];
        if (value == '+') {
            value = ' ';
        } else if (value == '%') {
            const int high = hex_digit(encoded[index + 1U]);
            const int low = encoded[index + 1U] != '\0'
                                ? hex_digit(encoded[index + 2U]) : -1;
            if (high < 0 || low < 0) return ESP_ERR_INVALID_ARG;
            value = (unsigned char)((high << 4) | low);
            index += 2U;
        }
        if (value == 0U || output + 1U >= path_size) return ESP_ERR_INVALID_SIZE;
        path[output++] = (char)value;
    }
    path[output] = '\0';
    return flash_path_is_safe(path) ? ESP_OK : ESP_ERR_INVALID_ARG;
}

static esp_err_t send_json_string_chunked(httpd_req_t *request,
                                          const char *value, size_t length)
{
    static const char hex[] = "0123456789abcdef";
    char chunk[128];
    size_t used = 0U;
    for (size_t index = 0U; index < length; ++index) {
        const unsigned char ch = (unsigned char)value[index];
        char escaped[6];
        size_t escaped_length = 1U;
        escaped[0] = (char)ch;
        if (ch == '"' || ch == '\\') {
            escaped[0] = '\\';
            escaped[1] = (char)ch;
            escaped_length = 2U;
        } else if (ch < 0x20U) {
            escaped[0] = '\\'; escaped[1] = 'u';
            escaped[2] = '0'; escaped[3] = '0';
            escaped[4] = hex[ch >> 4]; escaped[5] = hex[ch & 0x0fU];
            escaped_length = 6U;
        }
        if (used + escaped_length > sizeof(chunk)) {
            const esp_err_t error = httpd_resp_send_chunk(request, chunk, (ssize_t)used);
            if (error != ESP_OK) return error;
            used = 0U;
        }
        memcpy(chunk + used, escaped, escaped_length);
        used += escaped_length;
    }
    return used > 0U
        ? httpd_resp_send_chunk(request, chunk, (ssize_t)used) : ESP_OK;
}

static esp_err_t flash_send_error(httpd_req_t *request,
                                  const char *status, const char *reason)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    char body[160];
    const int length = snprintf(body, sizeof(body),
                                "{\"available\":false,\"reason\":\"%s\"}", reason);
    if (length < 0 || (size_t)length >= sizeof(body)) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not prepare flash filesystem error.");
    }
    return httpd_resp_send(request, body, length);
}

static esp_err_t flash_files_get_handler(httpd_req_t *request)
{
    if (web_auth_require_session(request) != ESP_OK) return ESP_OK;
    if (!storage_manager_flash_is_mounted()) {
        return flash_send_error(request, "409 Conflict", "not_mounted");
    }

    char relative_path[STORAGE_MANAGER_FLASH_PATH_MAX] = {0};
    esp_err_t error = flash_path_from_query(request, relative_path,
                                            sizeof(relative_path));
    if (error != ESP_OK) return flash_send_error(request, "400 Bad Request", "invalid_path");

    storage_manager_entry_t *entries = heap_caps_calloc(
        WEB_FLASH_FILE_LIST_LIMIT, sizeof(*entries), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (entries == NULL) {
        entries = calloc(WEB_FLASH_FILE_LIST_LIMIT, sizeof(*entries));
    }
    if (entries == NULL) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Not enough memory for the flash directory listing.");
    }

    size_t count = 0U;
    bool truncated = false;
    error = storage_manager_flash_list(relative_path, entries,
                                       WEB_FLASH_FILE_LIST_LIMIT, &count, &truncated);
    if (error != ESP_OK) {
        free(entries);
        return flash_send_error(request,
                                error == ESP_ERR_NOT_FOUND ? "404 Not Found" : "500 Internal Server Error",
                                error == ESP_ERR_NOT_FOUND ? "directory_not_found" : "list_failed");
    }

    char header[STORAGE_MANAGER_FLASH_PATH_MAX + 64U];
    const int header_length = snprintf(header, sizeof(header),
                                       "{\"available\":true,\"path\":\"/%s\",\"items\":[",
                                       relative_path);
    if (header_length < 0 || (size_t)header_length >= sizeof(header)) {
        free(entries);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "Could not prepare flash directory response.");
    }
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    error = httpd_resp_send_chunk(request, header, header_length);
    for (size_t index = 0U; error == ESP_OK && index < count; ++index) {
        const storage_manager_entry_t *entry = &entries[index];
        error = httpd_resp_send_chunk(request, index == 0U ? "{\"name\":\"" : ",{\"name\":\"",
                                      index == 0U ? 9 : 10);
        if (error == ESP_OK) error = send_json_string_chunked(request, entry->name, strlen(entry->name));
        char tail[96];
        const int tail_length = snprintf(tail, sizeof(tail),
                                         "\",\"type\":\"%s\",\"size_bytes\":%llu}",
                                         entry->type == STORAGE_ENTRY_FLASH_DIRECTORY ? "directory" : "file",
                                         (unsigned long long)entry->size_bytes);
        if (error == ESP_OK && tail_length > 0 && (size_t)tail_length < sizeof(tail)) {
            error = httpd_resp_send_chunk(request, tail, tail_length);
        }
    }
    char closing[96];
    const int closing_length = snprintf(closing, sizeof(closing),
                                        "],\"count\":%u,\"truncated\":%s}",
                                        (unsigned)count, truncated ? "true" : "false");
    if (error == ESP_OK && closing_length > 0 && (size_t)closing_length < sizeof(closing)) {
        error = httpd_resp_send_chunk(request, closing, closing_length);
    }
    if (error == ESP_OK) error = httpd_resp_send_chunk(request, NULL, 0);
    free(entries);
    return error;
}

static esp_err_t flash_files_read_handler(httpd_req_t *request)
{
    if (web_auth_require_session(request) != ESP_OK) return ESP_OK;
    if (!storage_manager_flash_is_mounted()) return flash_send_error(request, "409 Conflict", "not_mounted");
    char path[STORAGE_MANAGER_FLASH_PATH_MAX] = {0};
    if (flash_path_from_query(request, path, sizeof(path)) != ESP_OK || path[0] == '\0') {
        return flash_send_error(request, "400 Bad Request", "invalid_path");
    }
    char preview[WEB_FLASH_PREVIEW_BYTES + 1U] = {0};
    uint64_t file_size = 0U;
    const esp_err_t error = storage_manager_flash_read_preview(
        path, preview, sizeof(preview), &file_size);
    if (error == ESP_ERR_INVALID_SIZE) {
        httpd_resp_set_status(request, "413 Payload Too Large");
        httpd_resp_set_type(request, "application/json");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        char body[192];
        const int length = snprintf(body, sizeof(body),
                                    "{\"available\":false,\"reason\":\"preview_too_large\",\"size_bytes\":%llu,\"max_preview_bytes\":%llu}",
                                    (unsigned long long)file_size,
                                    (unsigned long long)STORAGE_MANAGER_FLASH_PREVIEW_MAX_FILE_BYTES);
        memset(preview, 0, sizeof(preview));
        return (length > 0 && (size_t)length < sizeof(body))
                   ? httpd_resp_send(request, body, length)
                   : httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Preview response failed.");
    }
    if (error != ESP_OK) {
        memset(preview, 0, sizeof(preview));
        return flash_send_error(request,
                                error == ESP_ERR_NOT_FOUND ? "404 Not Found" : "500 Internal Server Error",
                                error == ESP_ERR_NOT_FOUND ? "file_not_found" : "read_failed");
    }
    const bool binary_preview = strncmp(preview, "Binary file (", 13U) == 0;
    const char *name = strrchr(path, '/') != NULL ? strrchr(path, '/') + 1 : path;
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    char head[160];
    int length = snprintf(head, sizeof(head), "{\"available\":true,\"name\":\"");
    esp_err_t send_error = (length > 0 && (size_t)length < sizeof(head))
                               ? httpd_resp_send_chunk(request, head, length) : ESP_FAIL;
    if (send_error == ESP_OK) send_error = send_json_string_chunked(request, name, strlen(name));
    char meta[160];
    length = snprintf(meta, sizeof(meta),
                      "\",\"size_bytes\":%llu,\"binary\":%s,\"preview_mode\":\"%s\",\"truncated\":%s,\"preview\":\"",
                      (unsigned long long)file_size,
                      binary_preview ? "true" : "false",
                      binary_preview ? "binary" : "text",
                      (!binary_preview && file_size > strlen(preview)) ? "true" : "false");
    if (send_error == ESP_OK && length > 0 && (size_t)length < sizeof(meta)) {
        send_error = httpd_resp_send_chunk(request, meta, length);
    }
    if (send_error == ESP_OK) send_error = send_json_string_chunked(request, preview, strlen(preview));
    if (send_error == ESP_OK) send_error = httpd_resp_send_chunk(request, "\"}", 2);
    if (send_error == ESP_OK) send_error = httpd_resp_send_chunk(request, NULL, 0);
    memset(preview, 0, sizeof(preview));
    return send_error;
}

static esp_err_t flash_files_download_handler(httpd_req_t *request)
{
    if (web_auth_require_session(request) != ESP_OK) return ESP_OK;
    if (!storage_manager_flash_is_mounted()) return flash_send_error(request, "409 Conflict", "not_mounted");
    char path[STORAGE_MANAGER_FLASH_PATH_MAX] = {0};
    if (flash_path_from_query(request, path, sizeof(path)) != ESP_OK || path[0] == '\0') {
        return flash_send_error(request, "400 Bad Request", "invalid_path");
    }
    char full_path[STORAGE_MANAGER_FLASH_PATH_MAX + 16U] = {0};
    const int full_length = snprintf(full_path, sizeof(full_path), "%s/%s",
                                     STORAGE_MANAGER_FLASH_MOUNT_POINT, path);
    if (full_length < 0 || (size_t)full_length >= sizeof(full_path)) {
        return flash_send_error(request, "400 Bad Request", "invalid_path");
    }
    esp_err_t error = storage_manager_flash_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return flash_send_error(request, "503 Service Unavailable", "busy");
    struct stat info = {0};
    if (stat(full_path, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0 ||
        (uint64_t)info.st_size > WEB_FLASH_TRANSFER_LIMIT) {
        storage_manager_flash_io_unlock();
        return flash_send_error(request, "404 Not Found", "file_not_found_or_too_large");
    }
    FILE *file = fopen(full_path, "rb");
    if (file == NULL) {
        storage_manager_flash_io_unlock();
        return flash_send_error(request, "500 Internal Server Error", "open_failed");
    }
    const char *name = strrchr(path, '/') != NULL ? strrchr(path, '/') + 1 : path;
    char disposition[STORAGE_MANAGER_ENTRY_NAME_MAX + 64U];
    const int disposition_length = snprintf(disposition, sizeof(disposition),
                                            "attachment; filename=\"%s\"", name);
    if (disposition_length < 0 || (size_t)disposition_length >= sizeof(disposition)) {
        fclose(file);
        storage_manager_flash_io_unlock();
        return flash_send_error(request, "400 Bad Request", "filename_too_long");
    }
    httpd_resp_set_type(request, "application/octet-stream");
    httpd_resp_set_hdr(request, "Content-Disposition", disposition);
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    uint8_t chunk[WEB_FLASH_TRANSFER_CHUNK];
    uint64_t remaining = (uint64_t)info.st_size;
    while (remaining > 0U && error == ESP_OK) {
        const size_t requested = remaining > sizeof(chunk) ? sizeof(chunk) : (size_t)remaining;
        const size_t received = fread(chunk, 1U, requested, file);
        if (received == 0U) { error = ESP_FAIL; break; }
        error = httpd_resp_send_chunk(request, (const char *)chunk, (ssize_t)received);
        remaining -= received;
    }
    memset(chunk, 0, sizeof(chunk));
    if (fclose(file) != 0 && error == ESP_OK) error = ESP_FAIL;
    storage_manager_flash_io_unlock();
    if (error == ESP_OK && remaining == 0U) error = httpd_resp_send_chunk(request, NULL, 0);
    return error;
}

static esp_err_t flash_files_upload_handler(httpd_req_t *request)
{
    if ((uint64_t)request->content_len > WEB_FLASH_TRANSFER_LIMIT) {
        return flash_send_error(request, "413 Payload Too Large", "upload_too_large");
    }
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;
    if (!web_auth_origin_is_same_site(request)) {
        return flash_send_error(request, "403 Forbidden", "same_origin_required");
    }
    if (!storage_manager_flash_is_mounted()) return flash_send_error(request, "409 Conflict", "not_mounted");
    char path[STORAGE_MANAGER_FLASH_PATH_MAX] = {0};
    if (flash_path_from_query(request, path, sizeof(path)) != ESP_OK || path[0] == '\0') {
        return flash_send_error(request, "400 Bad Request", "invalid_path");
    }
    const char *leaf = strrchr(path, '/') != NULL ? strrchr(path, '/') + 1 : path;
    if (strncmp(leaf, ".yotta-upload-", 14U) == 0) {
        return flash_send_error(request, "409 Conflict", "reserved_upload_staging_name");
    }
    char full_path[STORAGE_MANAGER_FLASH_PATH_MAX + 16U] = {0};
    (void)snprintf(full_path, sizeof(full_path), "%s/%s", STORAGE_MANAGER_FLASH_MOUNT_POINT, path);

    esp_err_t error = storage_manager_flash_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return flash_send_error(request, "503 Service Unavailable", "busy");
    struct stat info = {0};
    if (stat(full_path, &info) == 0) {
        storage_manager_flash_io_unlock();
        return flash_send_error(request, "409 Conflict", "file_exists");
    }
    if (errno != ENOENT) {
        storage_manager_flash_io_unlock();
        return flash_send_error(request, "500 Internal Server Error", "target_check_failed");
    }
    char parent[STORAGE_MANAGER_FLASH_PATH_MAX + 16U];
    (void)strlcpy(parent, full_path, sizeof(parent));
    char *separator = strrchr(parent, '/');
    if (separator == NULL) { storage_manager_flash_io_unlock(); return flash_send_error(request, "400 Bad Request", "invalid_path"); }
    *separator = '\0';
    struct stat parent_info = {0};
    if (stat(parent, &parent_info) != 0 || !S_ISDIR(parent_info.st_mode)) {
        storage_manager_flash_io_unlock();
        return flash_send_error(request, "409 Conflict", "directory_missing");
    }
    char temporary[STORAGE_MANAGER_FLASH_PATH_MAX + 48U];
    const int temporary_length = snprintf(temporary, sizeof(temporary),
        "%s/.yotta-upload-%08lx.tmp", parent, (unsigned long)(uint32_t)esp_timer_get_time());
    if (temporary_length < 0 || (size_t)temporary_length >= sizeof(temporary)) {
        storage_manager_flash_io_unlock();
        return flash_send_error(request, "400 Bad Request", "path_too_long");
    }
    FILE *file = fopen(temporary, "wb");
    if (file == NULL) {
        storage_manager_flash_io_unlock();
        return flash_send_error(request, "500 Internal Server Error", "temporary_file_create_failed");
    }
    uint8_t chunk[WEB_FLASH_TRANSFER_CHUNK];
    size_t remaining = request->content_len;
    unsigned timeouts = 0U;
    bool failed = false;
    while (remaining > 0U) {
        const size_t wanted = remaining > sizeof(chunk) ? sizeof(chunk) : remaining;
        const int received = httpd_req_recv(request, (char *)chunk, wanted);
        if (received == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 5U) continue;
        if (received <= 0) { failed = true; break; }
        timeouts = 0U;
        if (fwrite(chunk, 1U, (size_t)received, file) != (size_t)received) {
            failed = true; break;
        }
        remaining -= (size_t)received;
    }
    memset(chunk, 0, sizeof(chunk));
    if (fflush(file) != 0) failed = true;
    if (fclose(file) != 0) failed = true;
    if (failed) {
        (void)remove(temporary);
        storage_manager_flash_io_unlock();
        ESP_LOGW(TAG, "LittleFS upload receive/write failed for %s", path);
        return ESP_FAIL;
    }
    if (stat(full_path, &info) == 0 || errno != ENOENT || rename(temporary, full_path) != 0) {
        (void)remove(temporary);
        storage_manager_flash_io_unlock();
        return flash_send_error(request, "409 Conflict", "upload_finalize_failed");
    }
    storage_manager_flash_io_unlock();
    httpd_resp_set_status(request, "201 Created");
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, "{\"available\":true,\"uploaded\":true}");
}

static esp_err_t flash_files_manage_handler(httpd_req_t *request)
{
    if (request->content_len != 0U) return flash_send_error(request, "400 Bad Request", "unexpected_request_body");
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;
    if (!web_auth_origin_is_same_site(request)) return flash_send_error(request, "403 Forbidden", "same_origin_required");
    if (!storage_manager_flash_is_mounted()) return flash_send_error(request, "409 Conflict", "not_mounted");

    char query[STORAGE_MANAGER_FLASH_PATH_MAX * 3U + 64U] = {0};
    char action[16] = {0};
    const size_t query_length = httpd_req_get_url_query_len(request);
    if (query_length == 0U || query_length >= sizeof(query) ||
        httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "action", action, sizeof(action)) != ESP_OK) {
        return flash_send_error(request, "400 Bad Request", "invalid_action");
    }
    char path[STORAGE_MANAGER_FLASH_PATH_MAX] = {0};
    if (flash_path_from_query(request, path, sizeof(path)) != ESP_OK || path[0] == '\0') {
        return flash_send_error(request, "400 Bad Request", "invalid_path");
    }
    const char *leaf = strrchr(path, '/') != NULL ? strrchr(path, '/') + 1 : path;
    if (strncmp(leaf, ".yotta-upload-", 14U) == 0) return flash_send_error(request, "409 Conflict", "reserved_upload_staging_name");
    char full_path[STORAGE_MANAGER_FLASH_PATH_MAX + 16U] = {0};
    (void)snprintf(full_path, sizeof(full_path), "%s/%s", STORAGE_MANAGER_FLASH_MOUNT_POINT, path);

    esp_err_t error = storage_manager_flash_io_lock(pdMS_TO_TICKS(10000));
    if (error != ESP_OK) return flash_send_error(request, "503 Service Unavailable", "busy");
    if (strcmp(action, "mkdir") == 0) {
        struct stat info = {0};
        if (stat(full_path, &info) == 0) {
            storage_manager_flash_io_unlock();
            return flash_send_error(request, "409 Conflict", "entry_exists");
        }
        if (errno != ENOENT || mkdir(full_path, 0775) != 0) {
            const int saved_errno = errno;
            storage_manager_flash_io_unlock();
            return flash_send_error(request,
                saved_errno == ENOENT ? "409 Conflict" : "500 Internal Server Error",
                saved_errno == ENOENT ? "directory_missing" : "directory_create_failed");
        }
    } else if (strcmp(action, "delete") == 0) {
        struct stat info = {0};
        if (stat(full_path, &info) != 0) {
            storage_manager_flash_io_unlock();
            return flash_send_error(request, "404 Not Found", "entry_not_found");
        }
        const int result = S_ISDIR(info.st_mode) ? rmdir(full_path) : unlink(full_path);
        if (result != 0) {
            const int saved_errno = errno;
            storage_manager_flash_io_unlock();
            return flash_send_error(request,
                (saved_errno == ENOTEMPTY || saved_errno == EEXIST) ? "409 Conflict" : "500 Internal Server Error",
                (saved_errno == ENOTEMPTY || saved_errno == EEXIST) ? "directory_not_empty" : "delete_failed");
        }
    } else {
        storage_manager_flash_io_unlock();
        return flash_send_error(request, "400 Bad Request", "unsupported_action");
    }
    storage_manager_flash_io_unlock();
    httpd_resp_set_status(request, "201 Created");
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, "{\"available\":true,\"changed\":true}");
}

static esp_err_t flash_files_format_handler(httpd_req_t *request)
{
    if (request->content_len != 0U) return flash_send_error(request, "400 Bad Request", "unexpected_request_body");
    if (web_auth_require_admin_session(request) != ESP_OK) return ESP_OK;
    if (!web_auth_origin_is_same_site(request)) return flash_send_error(request, "403 Forbidden", "same_origin_required");
    const esp_err_t error = storage_manager_flash_format();
    if (error != ESP_OK) {
        return flash_send_error(request,
                                error == ESP_ERR_INVALID_STATE ? "409 Conflict" : "500 Internal Server Error",
                                error == ESP_ERR_INVALID_STATE ? "already_mounted" : "format_failed");
    }
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, "{\"available\":true,\"formatted\":true}");
}

esp_err_t web_flash_files_register(httpd_handle_t server)
{
    if (server == NULL) return ESP_ERR_INVALID_ARG;
    const httpd_uri_t uris[] = {
        {.uri = "/api/flash-files", .method = HTTP_GET, .handler = flash_files_get_handler},
        {.uri = "/api/flash-files/read", .method = HTTP_GET, .handler = flash_files_read_handler},
        {.uri = "/api/flash-files/download", .method = HTTP_GET, .handler = flash_files_download_handler},
        {.uri = "/api/flash-files/upload", .method = HTTP_POST, .handler = flash_files_upload_handler},
        {.uri = "/api/flash-files/manage", .method = HTTP_POST, .handler = flash_files_manage_handler},
        {.uri = "/api/flash-files/format", .method = HTTP_POST, .handler = flash_files_format_handler},
    };
    for (size_t index = 0U; index < sizeof(uris) / sizeof(uris[0]); ++index) {
        const esp_err_t error = httpd_register_uri_handler(server, &uris[index]);
        if (error != ESP_OK) return error;
    }
    return ESP_OK;
}
