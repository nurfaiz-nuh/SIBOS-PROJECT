#include "terminal_command.h"

#include "project_config.h"

#if SIBOS_CFG_TERMINAL_COMMAND_ENABLE

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>

#include "device_data.h"
#include "device_monitor.h"
#include "control_manager.h"
#include "esp_log.h"
#include "sys_mon.h"
#include "wifi_manager.h"
#if defined(CONFIG_OPEN_METEO_WEATHER_ENABLE) && CONFIG_OPEN_METEO_WEATHER_ENABLE
#include "telemetry_weather.h"
#endif
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "lvgl_master.h"
#include "widgets/top_panel/top_panel_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
#include "sd_card.h"
#include "storage_manager.h"
#endif

#if defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG) && CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#define TERMINAL_USB_VFS_PATH "/dev/usbserjtag"
#else
#error "Interactive terminal commands require USB Serial/JTAG as the primary console"
#endif

#define TERMINAL_COMMAND_LINE_SIZE       TERMINAL_COMMAND_WEB_MAX_LENGTH
#define TERMINAL_CORE1_QUEUE_DEPTH       2
#define TERMINAL_CORE1_RESPONSE_TIMEOUT  pdMS_TO_TICKS(3000)
#define TERMINAL_COMMAND_POLL_MS         10
#define TERMINAL_WEB_COMMAND_TASK_STACK  6144U
#define TERMINAL_WEB_COMMAND_QUEUE_DEPTH 1U
#define TERMINAL_USB_COMMAND_TASK_STACK  6144U

typedef enum {
    COMMAND_DEVICE_INA226 = 0,
    COMMAND_DEVICE_DS3231,
    COMMAND_DEVICE_DS18B20,
    COMMAND_DEVICE_PZEM017,
    COMMAND_DEVICE_PZEM004T,
    COMMAND_DEVICE_SD_CARD,
    COMMAND_DEVICE_DISPLAY,
} command_device_t;

typedef enum {
    COMMAND_OPERATION_CHECK = 0,
    COMMAND_OPERATION_DATA,
    COMMAND_OPERATION_NAVIGATE,
    COMMAND_OPERATION_SET_THEME,
    COMMAND_OPERATION_SET_LANGUAGE,
} command_operation_t;

typedef struct {
    uint32_t request_id;
    command_device_t device;
    command_operation_t operation;
    uint8_t argument;
} core1_command_request_t;

typedef struct {
    uint32_t request_id;
    esp_err_t snapshot_error;
    device_data_snapshot_t snapshot;
    bool display_ready;
    uint16_t display_width;
    uint16_t display_height;
    bool navigation_succeeded;
    uint8_t active_page;
    bool ui_setting_succeeded;
    bool ui_setting_persisted;
    uint8_t active_setting;
} core1_command_response_t;

typedef struct {
    uint32_t request_id;
    char command[TERMINAL_COMMAND_LINE_SIZE];
} terminal_web_command_request_t;

static const char *TAG = "terminal_command";

static QueueHandle_t s_core1_request_queue;
static QueueHandle_t s_core1_response_queue;
static QueueHandle_t s_web_command_queue;
static SemaphoreHandle_t s_console_output_mutex;
static SemaphoreHandle_t s_web_command_state_mutex;
static uint32_t s_next_request_id;
static uint32_t s_web_command_id;
static bool s_web_command_active;
static bool s_web_command_done;
static bool s_web_output_capture;
static bool s_web_output_truncated;
static size_t s_web_output_length;
static EXT_RAM_BSS_ATTR char s_web_command_output[TERMINAL_COMMAND_WEB_OUTPUT_MAX];
static int s_usb_console_fd = -1;
static FILE *s_usb_console_output;

static void console_printf(const char *format, ...)
{
    if (s_console_output_mutex != NULL) {
        (void)xSemaphoreTakeRecursive(s_console_output_mutex, portMAX_DELAY);
    }

    va_list args;
    va_start(args, format);
    if (s_web_output_capture) {
        const size_t available =
            (s_web_output_length < sizeof(s_web_command_output))
                ? sizeof(s_web_command_output) - s_web_output_length
                : 0U;
        if (available > 1U) {
            const int written = vsnprintf(s_web_command_output + s_web_output_length,
                                          available, format, args);
            if (written < 0) {
                s_web_output_truncated = true;
            } else if ((size_t)written >= available) {
                s_web_output_length = sizeof(s_web_command_output) - 1U;
                s_web_output_truncated = true;
            } else {
                s_web_output_length += (size_t)written;
            }
        } else {
            s_web_output_truncated = true;
        }
    } else if (s_usb_console_output != NULL) {
        (void)vfprintf(s_usb_console_output, format, args);
        (void)fflush(s_usb_console_output);
    }
    va_end(args);

    if (s_console_output_mutex != NULL) {
        (void)xSemaphoreGiveRecursive(s_console_output_mutex);
    }
}

static const char *command_device_name(command_device_t device)
{
    switch (device) {
    case COMMAND_DEVICE_INA226: return "INA226";
    case COMMAND_DEVICE_DS3231: return "DS3231";
    case COMMAND_DEVICE_DS18B20: return "DS18B20";
    case COMMAND_DEVICE_PZEM017: return "PZEM-017";
    case COMMAND_DEVICE_PZEM004T: return "PZEM-004T";
    case COMMAND_DEVICE_SD_CARD: return "SD Card";
    case COMMAND_DEVICE_DISPLAY: return "Display";
    default: return "Unknown";
    }
}

static void print_help(void)
{
    console_printf("\nDevice commands (USB Serial/JTAG):\n");
    console_printf("  buzzer test               Trigger one diagnostic buzzer pulse\n");
    console_printf("  mem                       Read-only heap, storage and task-stack snapshot\n");
    console_printf("  wifi status               STA/AP state and assigned IP\n");
    console_printf("  net socket                Allocate and close one TCP socket\n");
    console_printf("  net resolve HOST          Resolve a hostname and list addresses\n");
    console_printf("  net diag HOST             Wi-Fi, DNS and socket diagnostic\n");
#if defined(CONFIG_OPEN_METEO_WEATHER_ENABLE) && CONFIG_OPEN_METEO_WEATHER_ENABLE
    console_printf("  weather status            Weather worker and last-request state\n");
    console_printf("  weather apply LAT LON TZ  Apply location and queue forecast\n");
    console_printf("  weather refresh           Queue forecast refresh\n");
    console_printf("  weather wait SECONDS      Wait up to 30 seconds for a fetch\n");
    console_printf("  weather diag              Weather, Wi-Fi, Open-Meteo DNS/socket probes and memory snapshot\n");
#endif
    console_printf("  ina check                 INA226 connectivity/status\n");
    console_printf("  rtc check                 DS3231 connectivity/status\n");
    console_printf("  dsb check                 DS18B20 1-Wire connectivity/status\n");
    console_printf("  pzdc check                PZEM-017 connectivity/status\n");
    console_printf("  pzac check                PZEM-004T connectivity/status\n");
    console_printf("  card check                SD-card mount status\n");
    console_printf("  card diag                 Read-only FAT directory/file diagnostics\n");
    console_printf("  disp check                Display/LVGL status (Core 1)\n");
    console_printf("  ui page <name>            Switch page on Core 1 (home, weather, charging, main-battery, discharging, mcu-battery, file-lists, logged-users, firmware, terminal)\n");
    console_printf("  ui page status            Report the active LVGL page on Core 1\n");
    console_printf("  ui log test               Generate INFO/WARN/ERROR records for the LVGL Terminal page\n");
    console_printf("  ui theme LIGHT|DARK      Change the UI theme on Core 1\n");
    console_printf("  ui language ENGLISH|INDONESIAN  Change UI language on Core 1\n");
    console_printf("\n");
    console_printf("  ina data [core0|core1]    INA226 measurements\n");
    console_printf("  rtc data [core0|core1]    RTC date/time and temperature\n");
    console_printf("  dsb data [core0|core1]    DS18B20 temperature measurement\n");
    console_printf("  pzdc data [core0|core1]   PZEM-017 DC measurements\n");
    console_printf("  pzac data [core0|core1]   PZEM-004T AC measurements\n");
    console_printf("  help                      Show this help\n");
    console_printf("\n");
    console_printf("Checks always run on the device-owning core; do not add a core name.\n");
    console_printf("Data defaults to Core 0; use core1 to test the Core 1 request path.\n");
    console_printf("'card data' is reserved; 'disp data' is unsupported.\n\n");
}

static bool parse_device(const char *token, command_device_t *device)
{
    if (strcasecmp(token, "ina") == 0) {
        *device = COMMAND_DEVICE_INA226;
    } else if (strcasecmp(token, "rtc") == 0) {
        *device = COMMAND_DEVICE_DS3231;
    } else if (strcasecmp(token, "dsb") == 0) {
        *device = COMMAND_DEVICE_DS18B20;
    } else if (strcasecmp(token, "pzdc") == 0) {
        *device = COMMAND_DEVICE_PZEM017;
    } else if (strcasecmp(token, "pzac") == 0) {
        *device = COMMAND_DEVICE_PZEM004T;
    } else if (strcasecmp(token, "card") == 0) {
        *device = COMMAND_DEVICE_SD_CARD;
    } else if (strcasecmp(token, "disp") == 0) {
        *device = COMMAND_DEVICE_DISPLAY;
    } else {
        return false;
    }
    return true;
}

static void print_sample_metadata(const device_data_snapshot_t *snapshot)
{
    const int64_t age_us = esp_timer_get_time() - snapshot->sampled_at_us;
    console_printf("Snapshot #%lu, age %.3f s\n",
                   (unsigned long)snapshot->sequence,
                   age_us >= 0 ? (double)age_us / 1000000.0 : 0.0);
}

static void print_device_status(const char *name,
                                device_status_t status,
                                esp_err_t last_error,
                                uint32_t init_attempts,
                                uint32_t consecutive_failures,
                                int64_t last_success_us,
                                int64_t next_retry_us)
{
    const int64_t now_us = esp_timer_get_time();

    console_printf("%s: %s\n", name, device_status_name(status));
    console_printf("  Init attempts: %lu | Consecutive failures: %lu\n",
                   (unsigned long)init_attempts,
                   (unsigned long)consecutive_failures);

    if (last_error == ESP_OK) {
        console_printf("  Last communication: OK\n");
    } else {
        console_printf("  Last error: %s\n", esp_err_to_name(last_error));
    }

    if (last_success_us > 0 && now_us >= last_success_us) {
        console_printf("  Last success: %.3f s ago\n",
                       (double)(now_us - last_success_us) / 1000000.0);
    } else {
        console_printf("  Last success: not recorded\n");
    }

    if (next_retry_us > now_us) {
        console_printf("  Next retry: in %.3f s\n",
                       (double)(next_retry_us - now_us) / 1000000.0);
    } else if (status == DEVICE_STATUS_UNINITIALIZED ||
               status == DEVICE_STATUS_UNAVAILABLE ||
               status == DEVICE_STATUS_RECOVERING) {
        console_printf("  Next retry: due\n");
    }
}

static esp_err_t load_latest_snapshot(device_data_snapshot_t *snapshot)
{
    esp_err_t err = device_data_get_snapshot(snapshot, 0);
    if (err == ESP_ERR_NOT_FOUND) {
        console_printf("No device snapshot has been published yet.\n");
    } else if (err != ESP_OK) {
        console_printf("Could not retrieve device snapshot: %s\n",
                       esp_err_to_name(err));
    }
    return err;
}

static void execute_check_core0(command_device_t device)
{
    if (device == COMMAND_DEVICE_SD_CARD) {
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
        if (sd_card_is_mounted()) {
            console_printf("SD Card: MOUNTED (already available at the application mount point)\n");
            return;
        }

        /*
         * Mounting is the non-destructive presence/connectivity check for this
         * SPI SD interface. Formatting is explicitly disabled; a failed mount
         * must never erase or reformat the card.
         */
        const esp_err_t mount_err = sd_card_mount("/sdcard", false);
        if (mount_err == ESP_OK) {
            console_printf("SD Card: READY (mounted at /sdcard)\n");
            console_printf("  Formatting: disabled\n");
        } else {
            console_printf("SD Card: NOT READY\n");
            console_printf("  Mount error: %s\n", esp_err_to_name(mount_err));
            console_printf("  Formatting: disabled; mount did not request a format\n");
        }
#else
        console_printf("SD Card: not included in this build.\n");
#endif
        return;
    }

    device_data_snapshot_t snapshot = {0};
    if (load_latest_snapshot(&snapshot) != ESP_OK) {
        return;
    }

    print_sample_metadata(&snapshot);
    switch (device) {
    case COMMAND_DEVICE_INA226:
        print_device_status("INA226", snapshot.ina226_status,
                            snapshot.ina226_last_error,
                            snapshot.ina226_init_attempts,
                            snapshot.ina226_consecutive_failures,
                            snapshot.ina226_last_success_us,
                            snapshot.ina226_next_retry_us);
        break;

    case COMMAND_DEVICE_DS18B20:
        console_printf("DS18B20: %s\n",
                       snapshot.ds18b20_temperature_valid ? "READY" : "NOT READY");
        console_printf("  Last error: %s\n",
                       esp_err_to_name(snapshot.ds18b20_temperature_last_error));
        if (snapshot.ds18b20_temperature_valid) {
            console_printf("  Temperature: %.2f C\n",
                           snapshot.ds18b20_temperature_c);
        }
        break;

    case COMMAND_DEVICE_DS3231:
        print_device_status("DS3231", snapshot.rtc_status,
                            snapshot.rtc_last_error,
                            snapshot.rtc_init_attempts,
                            snapshot.rtc_consecutive_failures,
                            snapshot.rtc_last_success_us,
                            snapshot.rtc_next_retry_us);
        break;

    case COMMAND_DEVICE_PZEM017:
        print_device_status("PZEM-017", snapshot.pzem017_status,
                            snapshot.pzem017_last_error,
                            snapshot.pzem017_init_attempts,
                            snapshot.pzem017_consecutive_failures,
                            snapshot.pzem017_last_success_us,
                            snapshot.pzem017_next_retry_us);
        break;

    case COMMAND_DEVICE_PZEM004T:
        print_device_status("PZEM-004T", snapshot.pzem004t_status,
                            snapshot.pzem004t_last_error,
                            snapshot.pzem004t_init_attempts,
                            snapshot.pzem004t_consecutive_failures,
                            snapshot.pzem004t_last_success_us,
                            snapshot.pzem004t_next_retry_us);
        break;

    default:
        console_printf("Unsupported Core 0 check request.\n");
        break;
    }
}

#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
#define SD_DIAG_DIRECTORY_ENTRY_LIMIT 64U
#define SD_DIAG_READ_PROBE_BYTES      32U

static void sd_diag_escape_name(const char *name, char *output, size_t output_size)
{
    if (output == NULL || output_size == 0U) return;
    output[0] = '\0';
    if (name == NULL) return;

    size_t used = 0U;
    const unsigned char *cursor = (const unsigned char *)name;
    for (; *cursor != 0U && used + 5U < output_size; ++cursor) {
        if (*cursor >= 0x20U && *cursor <= 0x7eU &&
            *cursor != '\\' && *cursor != '"') {
            output[used++] = (char)*cursor;
            output[used] = '\0';
        } else {
            const int written = snprintf(output + used, output_size - used,
                                         "\\x%02X", (unsigned)*cursor);
            if (written < 0 || (size_t)written >= output_size - used) break;
            used += (size_t)written;
        }
    }
    if (*cursor != 0U && output_size >= 4U) {
        const size_t marker = (used < output_size - 4U) ? used : output_size - 4U;
        memcpy(output + marker, "...", 4U);
    }
}

static void sd_diag_list_directory(const char *day)
{
    char full_path[STORAGE_MANAGER_SD_PATH_MAX + 16U] = {0};
    (void)snprintf(full_path, sizeof(full_path),
                   "%s/SIBOS/Telemetry/2026/12/%s",
                   STORAGE_MANAGER_SD_MOUNT_POINT, day);

    errno = 0;
    const int64_t open_started_us = esp_timer_get_time();
    DIR *directory = opendir(full_path);
    const int open_errno = (directory == NULL) ? errno : 0;
    const int64_t open_elapsed_us = esp_timer_get_time() - open_started_us;
    if (directory == NULL) {
        ESP_LOGW(TAG,
                 "SD diag directory: day=%s opendir=FAIL duration=%lld us errno=%d (%s)",
                 day, (long long)open_elapsed_us, open_errno,
                 strerror(open_errno));
        console_printf("  %s directory: opendir failed (errno=%d)\n",
                       day, open_errno);
        return;
    }

    size_t entry_count = 0U;
    size_t stat_failures = 0U;
    bool truncated = false;
    int readdir_errno = 0;
    const int64_t scan_started_us = esp_timer_get_time();

    while (entry_count < SD_DIAG_DIRECTORY_ENTRY_LIMIT) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        const int current_errno = errno;
        if (entry == NULL) {
            readdir_errno = current_errno;
            break;
        }
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        ++entry_count;

        char escaped_name[128] = {0};
        sd_diag_escape_name(entry->d_name, escaped_name, sizeof(escaped_name));

        char entry_path[STORAGE_MANAGER_SD_PATH_MAX +
                        STORAGE_MANAGER_ENTRY_NAME_MAX + 20U] = {0};
        const int path_length = snprintf(entry_path, sizeof(entry_path),
                                         "%s/%s", full_path, entry->d_name);
        if (path_length < 0 || (size_t)path_length >= sizeof(entry_path)) {
            ++stat_failures;
            ESP_LOGW(TAG,
                     "SD diag entry: day=%s index=%u name=\"%s\" path-too-long",
                     day, (unsigned)entry_count, escaped_name);
            continue;
        }

        struct stat info = {0};
        errno = 0;
        const int stat_result = stat(entry_path, &info);
        const int stat_errno = (stat_result == 0) ? 0 : errno;
        if (stat_result == 0) {
            ESP_LOGI(TAG,
                     "SD diag entry: day=%s index=%u name=\"%s\" type=%s size=%llu",
                     day, (unsigned)entry_count, escaped_name,
                     S_ISDIR(info.st_mode) ? "directory" : "file",
                     (unsigned long long)(S_ISDIR(info.st_mode) ? 0 : info.st_size));
        } else {
            ++stat_failures;
            ESP_LOGW(TAG,
                     "SD diag entry: day=%s index=%u name=\"%s\" stat=FAIL errno=%d (%s)",
                     day, (unsigned)entry_count, escaped_name,
                     stat_errno, strerror(stat_errno));
        }
    }

    if (entry_count == SD_DIAG_DIRECTORY_ENTRY_LIMIT && readdir_errno == 0) {
        errno = 0;
        struct dirent *extra = readdir(directory);
        const int extra_errno = errno;
        if (extra != NULL) {
            truncated = true;
        } else {
            readdir_errno = extra_errno;
        }
    }

    const int64_t scan_elapsed_us = esp_timer_get_time() - scan_started_us;
    errno = 0;
    const int close_result = closedir(directory);
    const int close_errno = (close_result == 0) ? 0 : errno;

    ESP_LOGI(TAG,
             "SD diag directory summary: day=%s opendir=%lld us scan=%lld us "
             "entries=%u stat_failures=%u truncated=%s readdir_errno=%d "
             "closedir=%d close_errno=%d",
             day, (long long)open_elapsed_us, (long long)scan_elapsed_us,
             (unsigned)entry_count, (unsigned)stat_failures,
             truncated ? "yes" : "no", readdir_errno,
             close_result, close_errno);
    console_printf("  %s directory: %u entries, %u stat failures, %s%s\n",
                   day, (unsigned)entry_count, (unsigned)stat_failures,
                   truncated ? "truncated" : "complete",
                   readdir_errno != 0 ? " (readdir error)" : "");
}

static void sd_diag_probe_file(const char *day, const char *filename)
{
    char full_path[STORAGE_MANAGER_SD_PATH_MAX + 16U] = {0};
    (void)snprintf(full_path, sizeof(full_path),
                   "%s/SIBOS/Telemetry/2026/12/%s/%s",
                   STORAGE_MANAGER_SD_MOUNT_POINT, day, filename);

    struct stat info = {0};
    errno = 0;
    int64_t stage_started_us = esp_timer_get_time();
    const int stat_result = stat(full_path, &info);
    const int stat_errno = (stat_result == 0) ? 0 : errno;
    const int64_t stat_elapsed_us = esp_timer_get_time() - stage_started_us;

    errno = 0;
    stage_started_us = esp_timer_get_time();
    const int descriptor = open(full_path, O_RDONLY);
    const int open_errno = (descriptor < 0) ? errno : 0;
    const int64_t open_elapsed_us = esp_timer_get_time() - stage_started_us;

    ssize_t bytes_read = -1;
    int read_errno = 0;
    int64_t read_elapsed_us = 0;
    if (descriptor >= 0) {
        uint8_t probe[SD_DIAG_READ_PROBE_BYTES] = {0};
        errno = 0;
        stage_started_us = esp_timer_get_time();
        bytes_read = read(descriptor, probe, sizeof(probe));
        read_errno = (bytes_read < 0) ? errno : 0;
        read_elapsed_us = esp_timer_get_time() - stage_started_us;

        errno = 0;
        const int close_result = close(descriptor);
        const int close_errno = (close_result == 0) ? 0 : errno;
        ESP_LOGI(TAG,
                 "SD diag file: %s/%s stat=%lld us rc=%d errno=%d "
                 "size=%lld open_ro=%lld us fd=%d errno=%d "
                 "read=%lld us bytes=%ld errno=%d close=%d close_errno=%d",
                 day, filename, (long long)stat_elapsed_us, stat_result,
                 stat_errno, (long long)(stat_result == 0 ? info.st_size : -1),
                 (long long)open_elapsed_us, descriptor,
                 open_errno, (long long)read_elapsed_us,
                 (long)bytes_read, read_errno, close_result, close_errno);
        console_printf("  %s/%s: stat=%lld ms open=%lld ms read=%ld bytes (%lld ms)\n",
                       day, filename,
                       (long long)(stat_elapsed_us / 1000LL),
                       (long long)(open_elapsed_us / 1000LL),
                       (long)bytes_read,
                       (long long)(read_elapsed_us / 1000LL));
    } else {
        ESP_LOGW(TAG,
                 "SD diag file: %s/%s stat=%lld us rc=%d errno=%d "
                 "size=%lld open_ro=FAIL duration=%lld us errno=%d (%s)",
                 day, filename, (long long)stat_elapsed_us, stat_result,
                 stat_errno, (long long)(stat_result == 0 ? info.st_size : -1),
                 (long long)open_elapsed_us, open_errno, strerror(open_errno));
        console_printf("  %s/%s: stat=%d open failed errno=%d\n",
                       day, filename, stat_result, open_errno);
    }
}

static void execute_sd_read_only_diagnostic(void)
{
    if (!sd_card_is_mounted()) {
        console_printf("SD Card: NOT MOUNTED; card diag did not mount it.\n");
        return;
    }

    const esp_err_t lock_error =
        storage_manager_sd_io_lock(pdMS_TO_TICKS(10000));
    if (lock_error != ESP_OK) {
        console_printf("SD diagnostic could not acquire the I/O lock: %s\n",
                       esp_err_to_name(lock_error));
        return;
    }

    ESP_LOGW(TAG,
             "Starting READ-ONLY SD diagnostics for 2026/12/07 and 2026/12/08; "
             "no create/write/delete/format/repair operations will be performed");
    console_printf("READ-ONLY SD diagnostic; no card contents will be changed.\n");
    console_printf("Directory listings (details in terminal_command logs):\n");

    sd_diag_list_directory("07");
    sd_diag_list_directory("08");

    static const char *const days[] = {"07", "08"};
    static const char *const files[] = {
        "electrical.csv", "environment.csv", "system.csv"
    };
    for (size_t day_index = 0U; day_index < sizeof(days) / sizeof(days[0]);
         ++day_index) {
        for (size_t file_index = 0U;
             file_index < sizeof(files) / sizeof(files[0]); ++file_index) {
            sd_diag_probe_file(days[day_index], files[file_index]);
        }
    }

    storage_manager_sd_io_unlock();
    ESP_LOGI(TAG, "Read-only SD directory/file diagnostic completed");
    console_printf("Diagnostic completed. Share terminal_command SD diag logs.\n");
}
#endif /* SIBOS_CFG_DEVICES_ENABLE_SD_CARD */

static void print_measurements(command_device_t device,
                               const device_data_snapshot_t *snapshot)
{
    print_sample_metadata(snapshot);

    switch (device) {
    case COMMAND_DEVICE_INA226:
        if (!snapshot->ina226_valid) {
            console_printf("INA226 has no valid measurement in the latest snapshot.\n");
            console_printf("Status: %s | Last error: %s\n",
                           device_status_name(snapshot->ina226_status),
                           esp_err_to_name(snapshot->ina226_last_error));
            return;
        }
        console_printf("INA226 measurements\n");
        console_printf("  Bus voltage : %.3f V\n", snapshot->ina226.bus_voltage_v);
        console_printf("  Shunt voltage: %.3f mV\n",
                       snapshot->ina226.shunt_voltage_v * 1000.0f);
        console_printf("  Current     : %.3f A\n", snapshot->ina226.current_a);
        console_printf("  Power       : %.3f W\n", snapshot->ina226.power_w);
        break;

    case COMMAND_DEVICE_DS3231:
        if (!snapshot->rtc_time_valid && !snapshot->rtc_temperature_valid) {
            console_printf("DS3231 has no valid time or temperature in the latest snapshot.\n");
            console_printf("Status: %s | Last error: %s\n",
                           device_status_name(snapshot->rtc_status),
                           esp_err_to_name(snapshot->rtc_last_error));
            return;
        }
        console_printf("DS3231 measurements\n");
        if (snapshot->rtc_time_valid) {
            const struct tm *t = &snapshot->date_time;
            console_printf("  Date: %04d-%02d-%02d\n",
                           t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
            console_printf("  Time: %02d:%02d:%02d\n",
                           t->tm_hour, t->tm_min, t->tm_sec);
        } else {
            console_printf("  Date/time: invalid (%s)\n",
                           esp_err_to_name(snapshot->rtc_last_error));
        }
        if (snapshot->rtc_temperature_valid) {
            console_printf("  Temperature: %.2f C\n", snapshot->rtc_temperature_c);
        } else {
            console_printf("  Temperature: unavailable\n");
        }
        break;

    case COMMAND_DEVICE_DS18B20:
        if (!snapshot->ds18b20_temperature_valid) {
            console_printf("DS18B20 has no valid measurement in the latest snapshot.\n");
            console_printf("Last error: %s\n",
                           esp_err_to_name(snapshot->ds18b20_temperature_last_error));
            return;
        }
        console_printf("DS18B20 measurements\n");
        console_printf("  Temperature: %.2f C\n",
                       snapshot->ds18b20_temperature_c);
        break;

    case COMMAND_DEVICE_PZEM004T:
        if (!snapshot->pzem004t_valid) {
            console_printf("PZEM-004T has no valid measurement in the latest snapshot.\n");
            console_printf("Status: %s | Last error: %s\n",
                           device_status_name(snapshot->pzem004t_status),
                           esp_err_to_name(snapshot->pzem004t_last_error));
            return;
        }
        console_printf("PZEM-004T (AC) measurements\n");
        console_printf("  Voltage    : %.1f V\n", snapshot->pzem004t.voltage_v);
        console_printf("  Current    : %.3f A\n", snapshot->pzem004t.current_a);
        console_printf("  Active power: %.1f W\n", snapshot->pzem004t.active_power_w);
        console_printf("  Frequency  : %.2f Hz\n", snapshot->pzem004t.frequency_hz);
        console_printf("  Power factor: %.2f\n", snapshot->pzem004t.power_factor);
        console_printf("  Energy     : %lu Wh\n",
                       (unsigned long)snapshot->pzem004t.energy_wh);
        console_printf("  Alarm      : %s\n",
                       snapshot->pzem004t.alarm ? "ON" : "off");
        break;

    case COMMAND_DEVICE_PZEM017:
        if (!snapshot->pzem017_valid) {
            console_printf("PZEM-017 has no valid measurement in the latest snapshot.\n");
            console_printf("Status: %s | Last error: %s\n",
                           device_status_name(snapshot->pzem017_status),
                           esp_err_to_name(snapshot->pzem017_last_error));
            return;
        }
        console_printf("PZEM-017 (DC) measurements\n");
        console_printf("  Voltage    : %.2f V\n", snapshot->pzem017.voltage_v);
        console_printf("  Current    : %.2f A\n", snapshot->pzem017.current_a);
        console_printf("  Power      : %.1f W\n", snapshot->pzem017.power_w);
        console_printf("  Energy     : %lu Wh\n",
                       (unsigned long)snapshot->pzem017.energy_wh);
        console_printf("  HV alarm   : %s\n",
                       snapshot->pzem017.high_voltage_alarm ? "ON" : "off");
        console_printf("  LV alarm   : %s\n",
                       snapshot->pzem017.low_voltage_alarm ? "ON" : "off");
        break;

    default:
        console_printf("No measurement output is available for %s.\n",
                       command_device_name(device));
        break;
    }

    console_printf("  Device status: %s\n",
                   device_status_name(device == COMMAND_DEVICE_DS18B20
                                          ? (snapshot->ds18b20_temperature_valid
                                                 ? DEVICE_STATUS_READY
                                                 : DEVICE_STATUS_UNAVAILABLE)
                                      : device == COMMAND_DEVICE_INA226
                                          ? snapshot->ina226_status
                                      : device == COMMAND_DEVICE_DS3231
                                          ? snapshot->rtc_status
                                      : device == COMMAND_DEVICE_PZEM004T
                                          ? snapshot->pzem004t_status
                                          : snapshot->pzem017_status));
}

static esp_err_t request_core1(command_device_t device,
                               command_operation_t operation,
                               uint8_t argument,
                               core1_command_response_t *response)
{
    if (s_core1_request_queue == NULL || s_core1_response_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    core1_command_request_t request = {
        .request_id = ++s_next_request_id,
        .device = device,
        .operation = operation,
        .argument = argument,
    };

    if (xQueueSend(s_core1_request_queue, &request, pdMS_TO_TICKS(100)) != pdPASS) {
        return ESP_ERR_TIMEOUT;
    }

    const TickType_t started = xTaskGetTickCount();
    for (;;) {
        const TickType_t elapsed = xTaskGetTickCount() - started;
        if (elapsed >= TERMINAL_CORE1_RESPONSE_TIMEOUT) {
            return ESP_ERR_TIMEOUT;
        }

        const TickType_t remaining = TERMINAL_CORE1_RESPONSE_TIMEOUT - elapsed;
        if (xQueueReceive(s_core1_response_queue, response, remaining) != pdPASS) {
            return ESP_ERR_TIMEOUT;
        }

        /* Ignore a late response left behind by an earlier timed-out request. */
        if (response->request_id == request.request_id) {
            return ESP_OK;
        }
    }
}

static void execute_data(command_device_t device, uint8_t target_core)
{
    if (device == COMMAND_DEVICE_SD_CARD) {
        console_printf("'card data' is reserved for a future implementation.\n");
        return;
    }
    if (device == COMMAND_DEVICE_DISPLAY) {
        console_printf("'disp data' is not supported; Display only provides 'check'.\n");
        return;
    }

    device_data_snapshot_t snapshot = {0};
    if (target_core == 0) {
        if (load_latest_snapshot(&snapshot) != ESP_OK) {
            return;
        }
    } else {
        core1_command_response_t response = {0};
        esp_err_t err = request_core1(device, COMMAND_OPERATION_DATA, 0U, &response);
        if (err != ESP_OK) {
            console_printf("Core 1 did not return the data request: %s\n",
                           esp_err_to_name(err));
            return;
        }
        if (response.snapshot_error != ESP_OK) {
            console_printf("Core 1 could not retrieve the latest snapshot: %s\n",
                           esp_err_to_name(response.snapshot_error));
            return;
        }
        snapshot = response.snapshot;
    }

    console_printf("Data request handled by Core %u (%s)\n",
                   (unsigned)target_core, command_device_name(device));
    print_measurements(device, &snapshot);
}

static void execute_display_check(void)
{
    core1_command_response_t response = {0};
    esp_err_t err = request_core1(COMMAND_DEVICE_DISPLAY,
                                  COMMAND_OPERATION_CHECK, 0U, &response);
    if (err != ESP_OK) {
        console_printf("Core 1 did not return the display check: %s\n",
                       esp_err_to_name(err));
        return;
    }

    console_printf("Display: %s\n",
                   response.display_ready ? "READY" : "NOT READY");
    if (response.display_ready) {
        console_printf("  Resolution: %u x %u\n",
                       (unsigned)response.display_width,
                       (unsigned)response.display_height);
    }
    console_printf("  Owner: Core 1 (LVGL)\n");
}

static bool parse_ui_page(const char *name, lvgl_master_page_t *page)
{
    if (name == NULL || page == NULL) return false;

    if (strcasecmp(name, "home") == 0) {
        *page = LVGL_MASTER_PAGE_HOME;
    } else if (strcasecmp(name, "weather") == 0) {
        *page = LVGL_MASTER_PAGE_WEATHER;
    } else if (strcasecmp(name, "charging") == 0) {
        *page = LVGL_MASTER_PAGE_CHARGING;
    } else if (strcasecmp(name, "main-battery") == 0 ||
               strcasecmp(name, "main_battery") == 0) {
        *page = LVGL_MASTER_PAGE_MAIN_BATTERY;
    } else if (strcasecmp(name, "discharging") == 0) {
        *page = LVGL_MASTER_PAGE_DISCHARGING;
    } else if (strcasecmp(name, "mcu-battery") == 0 ||
               strcasecmp(name, "mcu_battery") == 0) {
        *page = LVGL_MASTER_PAGE_MCU_BATTERY;
    } else if (strcasecmp(name, "file-lists") == 0 ||
               strcasecmp(name, "files") == 0) {
        *page = LVGL_MASTER_PAGE_FILE_LISTS;
    } else if (strcasecmp(name, "logged-users") == 0 ||
               strcasecmp(name, "users") == 0) {
        *page = LVGL_MASTER_PAGE_LOGGED_USERS;
    } else if (strcasecmp(name, "firmware") == 0 ||
               strcasecmp(name, "ota") == 0) {
        *page = LVGL_MASTER_PAGE_FIRMWARE;
    } else if (strcasecmp(name, "terminal") == 0 ||
               strcasecmp(name, "logs") == 0) {
        *page = LVGL_MASTER_PAGE_TERMINAL;
    } else {
        return false;
    }
    return true;
}

static const char *ui_page_name(uint8_t page)
{
    static const char *const names[LVGL_MASTER_PAGE_COUNT] = {
        "home", "weather", "charging", "main-battery", "discharging",
        "mcu-battery", "file-lists", "logged-users", "firmware", "terminal"
    };
    return page < LVGL_MASTER_PAGE_COUNT ? names[page] : "unknown";
}

static void execute_ui_page(const char *name)
{
    if (name != NULL && strcasecmp(name, "status") == 0) {
        core1_command_response_t status = {0};
        const esp_err_t status_error = request_core1(
            COMMAND_DEVICE_DISPLAY, COMMAND_OPERATION_CHECK, 0U, &status);
        if (status_error != ESP_OK) {
            console_printf("UI page status request failed: %s\n",
                           esp_err_to_name(status_error));
            return;
        }
        console_printf("UI page: %s (%u); display=%s, resolution=%ux%u; owner=Core 1\n",
                       ui_page_name(status.active_page),
                       (unsigned)status.active_page,
                       status.display_ready ? "READY" : "NOT READY",
                       (unsigned)status.display_width,
                       (unsigned)status.display_height);
        return;
    }

    lvgl_master_page_t requested_page;
    if (!parse_ui_page(name, &requested_page)) {
        console_printf("Unknown page '%s'. Use: home, weather, charging, main-battery, discharging, mcu-battery, file-lists, logged-users, firmware, terminal, status.\n",
                       name ? name : "");
        return;
    }

    core1_command_response_t response = {0};
    const esp_err_t error = request_core1(
        COMMAND_DEVICE_DISPLAY, COMMAND_OPERATION_NAVIGATE,
        (uint8_t)requested_page, &response);
    if (error != ESP_OK) {
        console_printf("UI navigation request failed: %s\n",
                       esp_err_to_name(error));
        return;
    }

    if (response.navigation_succeeded) {
        console_printf("UI page switched to %s on Core 1.\n", name);
    } else {
        console_printf("UI page switch was not completed (display_ready=%s, active_page=%u).\n",
                       response.display_ready ? "yes" : "no",
                       (unsigned)response.active_page);
    }
}

static void execute_ui_log_test(void)
{
    ESP_LOGI("ui_terminal_test", "INFO sample: LVGL terminal log capture is working");
    ESP_LOGW("ui_terminal_test", "WARN sample: this is a deliberate diagnostic warning");
    ESP_LOGE("ui_terminal_test", "ERROR sample: this is a deliberate diagnostic error");
    console_printf("Generated INFO, WARN and ERROR test records for the LVGL Terminal page.\n");
}

static void execute_ui_theme(const char *name)
{
    ui_theme_mode_t mode;
    if (name && strcasecmp(name, "dark") == 0) mode = UI_THEME_MODE_DARK;
    else if (name && strcasecmp(name, "light") == 0) mode = UI_THEME_MODE_LIGHT;
    else { console_printf("Use ui theme light or dark.\n"); return; }
    core1_command_response_t r = {0};
    esp_err_t e = request_core1(COMMAND_DEVICE_DISPLAY, COMMAND_OPERATION_SET_THEME, (uint8_t)mode, &r);
    if (e != ESP_OK) console_printf("UI theme request failed: %s\n", esp_err_to_name(e));
    else console_printf("UI theme %s: %s\n", name, r.ui_setting_succeeded ? "applied" : "not applied");
}

static void execute_ui_language(const char *name)
{
    ui_language_t language;
    if (name && (strcasecmp(name, "english") == 0 || strcasecmp(name, "en") == 0)) language = UI_LANGUAGE_ENGLISH;
    else if (name && (strcasecmp(name, "indonesian") == 0 || strcasecmp(name, "bahasa") == 0 || strcasecmp(name, "id") == 0)) language = UI_LANGUAGE_INDONESIAN;
    else { console_printf("Use ui language english or indonesian.\n"); return; }
    core1_command_response_t r = {0};
    esp_err_t e = request_core1(COMMAND_DEVICE_DISPLAY, COMMAND_OPERATION_SET_LANGUAGE, (uint8_t)language, &r);
    if (e != ESP_OK) {
        console_printf("UI language request failed: %s\n", esp_err_to_name(e));
    } else {
        const char *persist_status = r.ui_setting_persisted
            ? " (saved to NVS)" : " (NVS save failed)";
        console_printf("UI language %s: %s%s\n",
            language == UI_LANGUAGE_INDONESIAN ? "Indonesian" : "English",
            r.ui_setting_succeeded ? "applied" : "not applied",
            persist_status);
    }
}

static void print_memory_size(const char *label, uint64_t bytes)
{
    if (bytes >= (1024ULL * 1024ULL)) {
        console_printf("  %-20s %10.2f MiB (%llu bytes)\n", label,
                       (double)bytes / (1024.0 * 1024.0),
                       (unsigned long long)bytes);
    } else {
        console_printf("  %-20s %10.2f KiB (%llu bytes)\n", label,
                       (double)bytes / 1024.0,
                       (unsigned long long)bytes);
    }
}

static void print_heap_stats(const char *name, const sys_mon_heap_stats_t *heap)
{
    if (heap == NULL || !heap->valid) {
        console_printf("  %-20s unavailable\n", name);
        return;
    }
    console_printf("  %s\n", name);
    print_memory_size("total", heap->total_bytes);
    print_memory_size("free", heap->free_bytes);
    print_memory_size("minimum free", heap->minimum_free_bytes);
    print_memory_size("largest free block", heap->largest_free_block_bytes);
}

static void print_task_stack_stats(const char *name,
                                   const sys_mon_task_stack_stats_t *stack)
{
    if (stack == NULL || !stack->valid) {
        console_printf("  %-20s not sampled yet\n", name);
        return;
    }
    console_printf("  %-20s peak used=%lu/%lu bytes; minimum free=%lu bytes\n",
                   name, (unsigned long)stack->peak_used_bytes,
                   (unsigned long)stack->total_bytes,
                   (unsigned long)stack->minimum_free_bytes);
}

static void execute_memory_diagnostic(void)
{
    /* Reuse the Core-0 monitor's latest resource snapshot. It refreshes once
     * per polling cycle; avoid a second concurrent LittleFS statistics query. */
    device_data_snapshot_t latest = {0};
    const esp_err_t err = device_data_get_snapshot(&latest, pdMS_TO_TICKS(250));
    const sys_mon_snapshot_t *snapshot = &latest.system;
    if (err != ESP_OK) {
        console_printf("System resource snapshot failed: %s\n", esp_err_to_name(err));
        return;
    }

    console_printf("\nSystem resources (read-only), uptime %lu s\n",
                   (unsigned long)snapshot->uptime_seconds);
    print_heap_stats("Internal SRAM", &snapshot->internal_sram);
    print_heap_stats("PSRAM", &snapshot->psram);
    print_heap_stats("Internal DMA SRAM", &snapshot->internal_dma);

    console_printf("\nPersistent storage\n");
    if (snapshot->nvs.valid) {
        console_printf("  NVS entries: used=%lu free=%lu available=%lu total=%lu namespaces=%lu\n",
                       (unsigned long)snapshot->nvs.used_entries,
                       (unsigned long)snapshot->nvs.free_entries,
                       (unsigned long)snapshot->nvs.available_entries,
                       (unsigned long)snapshot->nvs.total_entries,
                       (unsigned long)snapshot->nvs.namespace_count);
        print_memory_size("NVS partition", snapshot->nvs.partition_size_bytes);
    } else {
        console_printf("  NVS statistics unavailable\n");
    }
    if (!snapshot->sd.enabled) {
        console_printf("  SD card: disabled in this build\n");
    } else if (!snapshot->sd.mounted) {
        console_printf("  SD card: enabled, not mounted\n");
    } else if (!snapshot->sd.valid) {
        console_printf("  SD card: mounted; capacity cache unavailable\n");
    } else {
        console_printf("  SD card: mounted\n");
        print_memory_size("SD total", snapshot->sd.total_bytes);
        print_memory_size("SD free", snapshot->sd.free_bytes);
    }
    if (!snapshot->littlefs.partition_present) {
        console_printf("  LittleFS: partition not present\n");
    } else if (!snapshot->littlefs.mounted || !snapshot->littlefs.valid) {
        console_printf("  LittleFS: partition present; stats unavailable/unmounted\n");
        print_memory_size("LittleFS partition", snapshot->littlefs.partition_size_bytes);
    } else {
        console_printf("  LittleFS: mounted\n");
        print_memory_size("LittleFS total", snapshot->littlefs.total_bytes);
        print_memory_size("LittleFS used", snapshot->littlefs.used_bytes);
        print_memory_size("LittleFS free", snapshot->littlefs.free_bytes);
    }

    console_printf("\nTask stack high-water marks (historical minimum free)\n");
    print_task_stack_stats("Core 0", &snapshot->task_stacks.core0_stack);
    print_task_stack_stats("Core 1", &snapshot->task_stacks.core1_stack);
    print_task_stack_stats("HTTP server", &snapshot->task_stacks.httpd_stack);
    print_task_stack_stats("Terminal USB", &snapshot->task_stacks.terminal_usb_stack);
    print_task_stack_stats("Terminal web", &snapshot->task_stacks.terminal_web_stack);
    print_task_stack_stats("Control switch", &snapshot->task_stacks.control_switch_stack);
    print_task_stack_stats("Control buzzer", &snapshot->task_stacks.control_buzzer_stack);
    console_printf("\nValues are sampled watermarks; 'not sampled yet' means no sample is recorded.\n\n");
}

static void print_wifi_status(void)
{
    wifi_manager_status_t status = {0};
    const esp_err_t error = wifi_manager_get_status(&status);
    if (error != ESP_OK) {
        console_printf("Wi-Fi status unavailable: %s\n", esp_err_to_name(error));
        return;
    }
    static const char *const names[] = {
        "DISABLED", "UNINITIALIZED", "DISCONNECTED", "CONNECTING",
        "OBTAINING_IP", "CONNECTED", "FAILED"
    };
    const unsigned index = (unsigned)status.state;
    console_printf("Wi-Fi STA: %s\n",
        index < sizeof(names) / sizeof(names[0]) ? names[index] : "UNKNOWN");
    console_printf("  SSID: %s | IP: %s | SoftAP: %s\n",
        status.ssid[0] ? status.ssid : "(none)",
        status.ip_address[0] ? status.ip_address : "(none)",
        status.ap_active ? "ACTIVE" : "INACTIVE");
    if (status.last_error != ESP_OK)
        console_printf("  Last error: %s\n", esp_err_to_name(status.last_error));
    if (status.disconnect_reason)
        console_printf("  Disconnect reason: %u\n", (unsigned)status.disconnect_reason);
}

#if defined(CONFIG_OPEN_METEO_WEATHER_ENABLE) && CONFIG_OPEN_METEO_WEATHER_ENABLE
static void print_weather_status(void)
{
    telemetry_weather_status_t s = {0};
    const esp_err_t err = telemetry_weather_get_status(&s);
    if (err != ESP_OK) {
        console_printf("Weather status unavailable: %s\n", esp_err_to_name(err));
        return;
    }
    const char *state = !s.started ? "NOT_STARTED" :
        !s.configured ? "NOT_CONFIGURED" :
        s.fetching ? "FETCHING" : s.refresh_queued ? "QUEUED" :
        s.available ? (s.last_error[0] ? "STALE" : "READY") :
        s.last_error[0] ? "ERROR" : "WAITING";
    console_printf("Weather: %s | available=%s fetching=%s queued=%s\n",
        state, s.available ? "yes" : "no", s.fetching ? "yes" : "no",
        s.refresh_queued ? "yes" : "no");
    if (s.configured)
        console_printf("  Location: %.6f, %.6f (%s)\n",
            s.latitude, s.longitude, s.timezone);
    if (s.attempted)
        console_printf("  Last attempt: %llu s ago\n",
            (unsigned long long)s.last_attempt_age_seconds);
    else
        console_printf("  Last attempt: not recorded\n");
    if (s.has_success)
        console_printf("  Last success: %llu s ago\n",
            (unsigned long long)s.last_success_age_seconds);
    else
        console_printf("  Last success: not recorded\n");
    console_printf("  Last error: %s\n", s.last_error[0] ? s.last_error : "(none)");
}

static void execute_weather_apply(const char *lat_text, const char *lon_text,
                                  const char *timezone)
{
    char *lat_end = NULL, *lon_end = NULL;
    const double lat = strtod(lat_text, &lat_end);
    const double lon = strtod(lon_text, &lon_end);
    if (lat_end == lat_text || *lat_end || lon_end == lon_text || *lon_end ||
        !isfinite(lat) || !isfinite(lon)) {
        console_printf("Usage: weather apply LAT LON TIMEZONE\n");
        return;
    }
    const esp_err_t err = telemetry_weather_set_location(lat, lon, timezone);
    console_printf("weather apply: %s\n",
        err == ESP_OK ? "location accepted; fetch queued" : esp_err_to_name(err));
    print_weather_status();
}

static void execute_weather_wait(const char *seconds_text)
{
    char *end = NULL;
    const unsigned long seconds = strtoul(seconds_text, &end, 10);
    if (end == seconds_text || *end || seconds < 1UL || seconds > 30UL) {
        console_printf("Usage: weather wait SECONDS (1..30)\n");
        return;
    }
    const int64_t deadline = esp_timer_get_time() + (int64_t)seconds * 1000000LL;
    telemetry_weather_status_t s = {0};
    do {
        if (telemetry_weather_get_status(&s) != ESP_OK) {
            console_printf("Weather status unavailable.\n");
            return;
        }
        if (!s.fetching && !s.refresh_queued) {
            console_printf("Weather worker is idle.\n");
            print_weather_status();
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    } while (esp_timer_get_time() < deadline);
    console_printf("Weather wait timed out after %lu s.\n", seconds);
    print_weather_status();
}

static void execute_socket_probe(void);
static void execute_dns_probe(const char *hostname);

static void execute_weather_diag(void)
{
    console_printf("\n=== WEATHER DIAGNOSTIC ===\n");
    print_wifi_status();
    print_weather_status();
    console_printf("\n=== OPEN-METEO DNS / SOCKET PROBES ===\n");
    execute_dns_probe("api.open-meteo.com");
    execute_socket_probe();
    console_printf("\n=== MEMORY DIAGNOSTIC ===\n");
    execute_memory_diagnostic();
}
#endif

static void execute_socket_probe(void)
{
    errno = 0;
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    const int socket_errno = errno;
    if (fd < 0) {
        console_printf("TCP socket allocation FAILED: errno=%d (%s)\n",
                       socket_errno, strerror(socket_errno));
        return;
    }
    console_printf("TCP socket allocation OK: fd=%d\n", fd);
    if (close(fd) != 0) {
        const int close_errno = errno;
        console_printf("Socket close FAILED: errno=%d (%s)\n",
                       close_errno, strerror(close_errno));
    } else {
        console_printf("Socket closed successfully.\n");
    }
}

static void execute_dns_probe(const char *hostname)
{
    struct addrinfo hints = {0};
    struct addrinfo *results = NULL;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = 0;

    errno = 0;
    const int result = getaddrinfo(hostname, NULL, &hints, &results);
    const int dns_errno = errno;
    if (result != 0) {
        console_printf("DNS FAILED for %s: getaddrinfo=%d, errno=%d\n",
                       hostname, result, dns_errno);
        return;
    }

    unsigned count = 0U;
    for (const struct addrinfo *entry = results; entry != NULL; entry = entry->ai_next) {
        char address[64] = {0};
        if (entry->ai_family == AF_INET) {
            const struct sockaddr_in *ip = (const struct sockaddr_in *)entry->ai_addr;
            (void)inet_ntop(AF_INET, &ip->sin_addr, address, sizeof(address));
        } else if (entry->ai_family == AF_INET6) {
            const struct sockaddr_in6 *ip = (const struct sockaddr_in6 *)entry->ai_addr;
            (void)inet_ntop(AF_INET6, &ip->sin6_addr, address, sizeof(address));
        }
        console_printf("  DNS address %u: family=%d %s\n", ++count,
                       entry->ai_family, address[0] ? address : "(unprintable)");
    }
    freeaddrinfo(results);
    console_printf("DNS resolution OK: %u address(es).\n", count);
}

static void process_command(char *line)
{
    char *tokens[5] = {0};
    size_t token_count = 0;
    char *save = NULL;

    for (char *token = strtok_r(line, " \t", &save);
         token != NULL && token_count < (sizeof(tokens) / sizeof(tokens[0]));
         token = strtok_r(NULL, " \t", &save)) {
        tokens[token_count++] = token;
    }

    if (token_count == 0) {
        return;
    }
    if (strcasecmp(tokens[0], "help") == 0 ||
        strcmp(tokens[0], "?") == 0) {
        print_help();
        return;
    }
    if (strcasecmp(tokens[0], "ui") == 0) {
        if (token_count == 3 && strcasecmp(tokens[1], "page") == 0) {
            execute_ui_page(tokens[2]);
        } else if (token_count == 3 && strcasecmp(tokens[1], "theme") == 0) {
            execute_ui_theme(tokens[2]);
        } else if (token_count == 3 &&
                   (strcasecmp(tokens[1], "language") == 0 ||
                    strcasecmp(tokens[1], "lang") == 0)) {
            execute_ui_language(tokens[2]);
        } else if (token_count == 3 &&
                   strcasecmp(tokens[1], "log") == 0 &&
                   strcasecmp(tokens[2], "test") == 0) {
            execute_ui_log_test();
        } else {
            console_printf("Usage: ui page NAME (including firmware), ui page status, ui log test, ui theme LIGHT or DARK, ui language ENGLISH or INDONESIAN\n");
        }
        return;
    }

    if (strcasecmp(tokens[0], "mem") == 0) {
        if (token_count != 1) {
            console_printf("Usage: mem\n");
        } else {
            execute_memory_diagnostic();
        }
        return;
    }


    if (strcasecmp(tokens[0], "wifi") == 0) {
        if (token_count == 2 && strcasecmp(tokens[1], "status") == 0) {
            print_wifi_status();
        } else {
            console_printf("Usage: wifi status\n");
        }
        return;
    }

    if (strcasecmp(tokens[0], "net") == 0) {
        if (token_count == 2 && strcasecmp(tokens[1], "socket") == 0) {
            execute_socket_probe();
        } else if (token_count == 3 && strcasecmp(tokens[1], "resolve") == 0) {
            execute_dns_probe(tokens[2]);
        } else if (token_count == 3 && strcasecmp(tokens[1], "diag") == 0) {
            print_wifi_status();
            execute_dns_probe(tokens[2]);
            execute_socket_probe();
        } else {
            console_printf("Usage: net socket | net resolve HOST | net diag HOST\n");
        }
        return;
    }

    if (strcasecmp(tokens[0], "weather") == 0) {
#if defined(CONFIG_OPEN_METEO_WEATHER_ENABLE) && CONFIG_OPEN_METEO_WEATHER_ENABLE
        if (token_count == 2 && strcasecmp(tokens[1], "status") == 0) {
            print_weather_status();
        } else if (token_count == 2 && strcasecmp(tokens[1], "refresh") == 0) {
            const esp_err_t err = telemetry_weather_request_refresh();
            console_printf("weather refresh: %s\n",
                err == ESP_OK ? "refresh queued" : esp_err_to_name(err));
            print_weather_status();
        } else if (token_count == 2 && strcasecmp(tokens[1], "diag") == 0) {
            execute_weather_diag();
        } else if (token_count == 3 && strcasecmp(tokens[1], "wait") == 0) {
            execute_weather_wait(tokens[2]);
        } else if (token_count == 5 && strcasecmp(tokens[1], "apply") == 0) {
            execute_weather_apply(tokens[2], tokens[3], tokens[4]);
        } else {
            console_printf("Usage: weather status | refresh | diag | wait SECONDS | apply LAT LON TIMEZONE\n");
        }
#else
        console_printf("Weather telemetry is not included in this build.\n");
#endif
        return;
    }

    if (strcasecmp(tokens[0], "buzzer") == 0) {
        if (token_count != 2 || strcasecmp(tokens[1], "test") != 0) {
            console_printf("Usage: buzzer test\n");
            return;
        }

        const esp_err_t err = control_manager_test_buzzer();
        if (err == ESP_OK) {
            console_printf("Buzzer test requested. Check the control_manager log for pin, active level and duration.\n");
        } else {
            console_printf("Buzzer test unavailable: %s\n", esp_err_to_name(err));
            console_printf("Check that Board control initialized successfully.\n");
        }
        return;
    }

    if (strcasecmp(tokens[0], "card") == 0 && token_count >= 2 &&
        strcasecmp(tokens[1], "diag") == 0) {
        if (token_count != 2) {
            console_printf("Usage: card diag\n");
        } else {
#if SIBOS_CFG_DEVICES_ENABLE_SD_CARD
            execute_sd_read_only_diagnostic();
#else
            console_printf("SD-card support is not included in this build.\n");
#endif
        }
        return;
    }

    command_device_t device;
    const size_t operation_index = 1;

    if (!parse_device(tokens[0], &device)) {
        console_printf("Unknown device '%s'. Type 'help' for commands.\n", tokens[0]);
        return;
    }

    if (token_count <= operation_index) {
        console_printf("Missing operation. Use 'check' or 'data'.\n");
        return;
    }

    const char *operation = tokens[operation_index];
    const size_t remaining = token_count - operation_index - 1;

    if (strcasecmp(operation, "check") == 0) {
        if (remaining != 0) {
            console_printf("A 'check' command cannot include a core argument.\n");
            return;
        }

        if (device == COMMAND_DEVICE_DISPLAY) {
            execute_display_check();
        } else {
            execute_check_core0(device);
        }
        return;
    }

    if (strcasecmp(operation, "data") == 0) {
        uint8_t target_core = 0;
        if (remaining > 1) {
            console_printf("Usage: <device> data [core0|core1]\n");
            return;
        }
        if (remaining == 1) {
            const char *core = tokens[operation_index + 1];
            if (strcasecmp(core, "core0") == 0) {
                target_core = 0;
            } else if (strcasecmp(core, "core1") == 0) {
                target_core = 1;
            } else {
                console_printf("Unknown core '%s'. Use core0 or core1.\n", core);
                return;
            }
        }
        execute_data(device, target_core);
        return;
    }

    console_printf("Unknown operation '%s'. Use 'check' or 'data'.\n", operation);
}

static void terminal_web_command_task(void *arg)
{
    (void)arg;
    terminal_web_command_request_t request;

    while (true) {
        if (xQueueReceive(s_web_command_queue, &request, portMAX_DELAY) != pdPASS) {
            continue;
        }

        (void)xSemaphoreTakeRecursive(s_console_output_mutex, portMAX_DELAY);
        s_web_output_length = 0U;
        s_web_output_truncated = false;
        s_web_command_output[0] = '\0';
        s_web_output_capture = true;
        process_command(request.command);
        sys_mon_sample_current_task_stack(SYS_MON_TASK_TERMINAL_WEB,
                                          SYS_MON_TERMINAL_TASK_STACK_SIZE_BYTES);
        s_web_output_capture = false;

        if (s_web_output_length == 0U) {
            (void)strlcpy(s_web_command_output,
                          "Command completed without text output.\n",
                          sizeof(s_web_command_output));
            s_web_output_length = strlen(s_web_command_output);
        }
        (void)xSemaphoreGiveRecursive(s_console_output_mutex);

        (void)xSemaphoreTake(s_web_command_state_mutex, portMAX_DELAY);
        if (request.request_id == s_web_command_id) {
            s_web_command_done = true;
        }
        (void)xSemaphoreGive(s_web_command_state_mutex);
    }
}

esp_err_t terminal_command_submit_web(const char *command,
                                      uint32_t *request_id)
{
    if (command == NULL || request_id == NULL ||
        s_web_command_queue == NULL ||
        s_web_command_state_mutex == NULL ||
        s_console_output_mutex == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    const size_t length = strnlen(command, TERMINAL_COMMAND_LINE_SIZE);
    if (length == 0U || length >= TERMINAL_COMMAND_LINE_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }
    for (size_t index = 0U; index < length; ++index) {
        const unsigned char value = (unsigned char)command[index];
        if (value < 0x20U || value > 0x7EU) {
            return ESP_ERR_INVALID_ARG;
        }
    }

    (void)xSemaphoreTake(s_web_command_state_mutex, portMAX_DELAY);
    if (s_web_command_active) {
        (void)xSemaphoreGive(s_web_command_state_mutex);
        return ESP_ERR_INVALID_STATE;
    }

    ++s_web_command_id;
    if (s_web_command_id == 0U) {
        ++s_web_command_id;
    }
    s_web_command_active = true;
    s_web_command_done = false;
    const uint32_t new_request_id = s_web_command_id;
    (void)xSemaphoreGive(s_web_command_state_mutex);

    (void)xSemaphoreTakeRecursive(s_console_output_mutex, portMAX_DELAY);
    s_web_output_length = 0U;
    s_web_output_truncated = false;
    s_web_output_capture = false;
    s_web_command_output[0] = '\0';
    (void)xSemaphoreGiveRecursive(s_console_output_mutex);

    terminal_web_command_request_t request = {0};
    request.request_id = new_request_id;
    (void)strlcpy(request.command, command, sizeof(request.command));
    if (xQueueSend(s_web_command_queue, &request, 0) != pdPASS) {
        (void)xSemaphoreTake(s_web_command_state_mutex, portMAX_DELAY);
        if (s_web_command_id == new_request_id) {
            s_web_command_active = false;
            s_web_command_done = false;
        }
        (void)xSemaphoreGive(s_web_command_state_mutex);
        return ESP_ERR_TIMEOUT;
    }

    *request_id = new_request_id;
    return ESP_OK;
}

esp_err_t terminal_command_get_web_result(uint32_t request_id,
                                          char *output,
                                          size_t output_size,
                                          bool *done,
                                          bool *truncated)
{
    if (request_id == 0U || output == NULL || output_size == 0U ||
        done == NULL || truncated == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_web_command_state_mutex == NULL ||
        s_console_output_mutex == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    output[0] = '\0';
    *done = false;
    *truncated = false;

    (void)xSemaphoreTake(s_web_command_state_mutex, portMAX_DELAY);
    if (!s_web_command_active || request_id != s_web_command_id) {
        (void)xSemaphoreGive(s_web_command_state_mutex);
        return ESP_ERR_NOT_FOUND;
    }
    *done = s_web_command_done;

    if (*done) {
        (void)xSemaphoreTakeRecursive(s_console_output_mutex, portMAX_DELAY);
        const size_t output_length = strlcpy(output, s_web_command_output,
                                             output_size);
        *truncated = s_web_output_truncated ||
                     output_length >= output_size;
        (void)xSemaphoreGiveRecursive(s_console_output_mutex);
        s_web_command_active = false;
        s_web_command_done = false;
    }
    (void)xSemaphoreGive(s_web_command_state_mutex);
    return ESP_OK;
}

static void terminal_command_task(void *arg)
{
    (void)arg;
    char line[TERMINAL_COMMAND_LINE_SIZE];
    size_t line_length = 0;
    bool line_overflow = false;
    bool swallow_lf = false;

    console_printf("\nUSB Serial/JTAG device command console ready. Type 'help'.\n");
    console_printf("device> ");

    while (true) {
        char c;
        const ssize_t received = read(s_usb_console_fd, &c, 1);

        if (received == 1) {
            if (c == '\n' && swallow_lf) {
                swallow_lf = false;
                continue;
            }
            swallow_lf = (c == '\r');

            if (c == '\r' || c == '\n') {
                console_printf("\n");
                if (line_overflow) {
                    console_printf("Command too long (maximum %u characters).\n",
                                   (unsigned)(TERMINAL_COMMAND_LINE_SIZE - 1));
                } else if (line_length > 0) {
                    line[line_length] = '\0';
                    if (s_console_output_mutex != NULL) {
                        (void)xSemaphoreTakeRecursive(s_console_output_mutex, portMAX_DELAY);
                    }
                    process_command(line);
                    if (s_console_output_mutex != NULL) {
                        (void)xSemaphoreGiveRecursive(s_console_output_mutex);
                    }
                }
                line_length = 0;
                line_overflow = false;
                console_printf("device> ");
            } else if (c == '\b' || c == 0x7f) {
                if (line_length > 0) {
                    --line_length;
                    console_printf("\b \b");
                }
                line_overflow = false;
            } else if (isprint((unsigned char)c) || c == '\t') {
                if (line_length < sizeof(line) - 1) {
                    line[line_length++] = c;
                    console_printf("%c", c);
                } else {
                    line_overflow = true;
                }
            }
        } else if (received < 0 &&
                   errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            ESP_LOGW(TAG, "USB Serial/JTAG read failed (errno=%d)", errno);
            vTaskDelay(pdMS_TO_TICKS(100));
        }

        sys_mon_sample_current_task_stack(SYS_MON_TASK_TERMINAL_USB,
                                          SYS_MON_TERMINAL_TASK_STACK_SIZE_BYTES);
        vTaskDelay(pdMS_TO_TICKS(TERMINAL_COMMAND_POLL_MS));
    }
}

esp_err_t terminal_command_start(void)
{
    if (s_core1_request_queue != NULL || s_core1_response_queue != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    s_core1_request_queue = xQueueCreate(TERMINAL_CORE1_QUEUE_DEPTH,
                                         sizeof(core1_command_request_t));
    s_core1_response_queue = xQueueCreate(TERMINAL_CORE1_QUEUE_DEPTH,
                                          sizeof(core1_command_response_t));
    s_web_command_queue = xQueueCreate(TERMINAL_WEB_COMMAND_QUEUE_DEPTH,
                                       sizeof(terminal_web_command_request_t));
    s_console_output_mutex = xSemaphoreCreateRecursiveMutex();
    s_web_command_state_mutex = xSemaphoreCreateMutex();
    if (s_core1_request_queue == NULL || s_core1_response_queue == NULL ||
        s_web_command_queue == NULL || s_console_output_mutex == NULL ||
        s_web_command_state_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    const BaseType_t web_worker_result = xTaskCreatePinnedToCore(
        terminal_web_command_task, "terminal_web_command",
        TERMINAL_WEB_COMMAND_TASK_STACK, NULL, 3, NULL, 0);
    if (web_worker_result != pdPASS) {
        ESP_LOGE(TAG, "Could not create browser command worker");
        return ESP_ERR_NO_MEM;
    }

    /*
     * Keep O_NONBLOCK cleared. ESP-IDF's default USB Serial/JTAG VFS mode
     * reads directly from the hardware RX FIFO when blocking mode is selected.
     * O_NONBLOCK instead checks the driver's RX ring buffer, which does not
     * exist unless usb_serial_jtag_driver_install() was called.
     */
    s_usb_console_fd = open(TERMINAL_USB_VFS_PATH, O_RDWR);
    if (s_usb_console_fd < 0) {
        ESP_LOGE(TAG, "Cannot open %s (errno=%d)", TERMINAL_USB_VFS_PATH, errno);
        return ESP_FAIL;
    }

    s_usb_console_output = fdopen(s_usb_console_fd, "w");
    if (s_usb_console_output == NULL) {
        ESP_LOGE(TAG, "Cannot create USB Serial/JTAG output stream (errno=%d)", errno);
        close(s_usb_console_fd);
        s_usb_console_fd = -1;
        return ESP_FAIL;
    }
    (void)setvbuf(s_usb_console_output, NULL, _IONBF, 0);

    const BaseType_t task_result = xTaskCreatePinnedToCore(
        terminal_command_task, "terminal_command",
        TERMINAL_USB_COMMAND_TASK_STACK, NULL, 4, NULL, 0);
    if (task_result != pdPASS) {
        ESP_LOGE(TAG, "Could not create USB Serial/JTAG command task");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "USB Serial/JTAG command console started on Core 0");
    return ESP_OK;
}

void terminal_command_core1_poll(bool display_ready,
                                 uint16_t display_width,
                                 uint16_t display_height)
{
    if (s_core1_request_queue == NULL || s_core1_response_queue == NULL) {
        return;
    }

    core1_command_request_t request;
    if (xQueueReceive(s_core1_request_queue, &request, 0) != pdPASS) {
        return;
    }

    const bool display_check =
        request.device == COMMAND_DEVICE_DISPLAY &&
        request.operation == COMMAND_OPERATION_CHECK;
    if (display_check) {
        ESP_LOGI(TAG,
                 "Core 1 received display-check request %lu (ready=%s, %ux%u)",
                 (unsigned long)request.request_id,
                 display_ready ? "yes" : "no",
                 (unsigned)display_width, (unsigned)display_height);
    }

    core1_command_response_t response = {
        .request_id = request.request_id,
        .snapshot_error = ESP_ERR_INVALID_STATE,
        .display_ready = display_ready,
        .display_width = display_width,
        .display_height = display_height,
        .active_page = (display_ready && request.device == COMMAND_DEVICE_DISPLAY)
                           ? (uint8_t)lvgl_master_get_active_page() : 0U,
    };

    if (request.operation == COMMAND_OPERATION_DATA) {
        response.snapshot_error = device_data_get_snapshot(&response.snapshot, 0);
    } else if (request.operation == COMMAND_OPERATION_NAVIGATE &&
               request.device == COMMAND_DEVICE_DISPLAY) {
        if (display_ready && request.argument < LVGL_MASTER_PAGE_COUNT) {
            lvgl_master_show_page((lvgl_master_page_t)request.argument);
            response.active_page = (uint8_t)lvgl_master_get_active_page();
            response.navigation_succeeded =
                response.active_page == request.argument;
        }
    }

    if (display_ready && request.device == COMMAND_DEVICE_DISPLAY) {
        if (request.operation == COMMAND_OPERATION_SET_THEME && request.argument <= (uint8_t)UI_THEME_MODE_DARK) {
            top_panel_config_set_theme_mode((ui_theme_mode_t)request.argument);
            response.active_setting = (uint8_t)ui_theme_get_mode();
            response.ui_setting_succeeded = response.active_setting == request.argument;
            response.ui_setting_persisted = true;
        } else if (request.operation == COMMAND_OPERATION_SET_LANGUAGE && request.argument <= (uint8_t)UI_LANGUAGE_INDONESIAN) {
            response.ui_setting_persisted = top_panel_config_set_language((ui_language_t)request.argument);
            response.active_setting = (uint8_t)ui_language_get();
            response.ui_setting_succeeded = response.active_setting == request.argument;
        }
    }

    const BaseType_t response_queued =
        xQueueSend(s_core1_response_queue, &response, 0);
    if (display_check) {
        ESP_LOGI(TAG, "Core 1 display-check response %s",
                 response_queued == pdPASS ? "queued" : "queue-full");
    }
}

#else

esp_err_t terminal_command_start(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t terminal_command_submit_web(const char *command,
                                      uint32_t *request_id)
{
    (void)command;
    (void)request_id;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t terminal_command_get_web_result(uint32_t request_id,
                                          char *output,
                                          size_t output_size,
                                          bool *done,
                                          bool *truncated)
{
    (void)request_id;
    if (output != NULL && output_size > 0U) output[0] = '\0';
    if (done != NULL) *done = false;
    if (truncated != NULL) *truncated = false;
    return ESP_ERR_NOT_SUPPORTED;
}

void terminal_command_core1_poll(bool display_ready,
                                 uint16_t display_width,
                                 uint16_t display_height)
{
    (void)display_ready;
    (void)display_width;
    (void)display_height;
}

#endif
