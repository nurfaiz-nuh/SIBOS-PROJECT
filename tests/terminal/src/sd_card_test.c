#include "sd_card_test.h"

#include <stdio.h>
#include <string.h>

#include "sd_card.h"
#include "terminal_test_common.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "test_sd_card";
static const char *MOUNT_PATH = "/sdcard";
static const char *TEST_FILE = "/sdcard/.terminal_device_test.txt";
static bool s_started;
static bool s_owns_mount;

esp_err_t sd_card_test_start(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    if (sd_card_is_mounted()) {
        s_owns_mount = false;
        s_started = true;
        ESP_LOGI(TAG, "Using SD card already mounted by the application");
        terminal_test_lock_give();
        return ESP_OK;
    }

    err = sd_card_mount(MOUNT_PATH, false);
    if (err == ESP_OK) {
        s_owns_mount = true;
        s_started = true;
        ESP_LOGI(TAG, "SD card mounted at %s", MOUNT_PATH);
    } else {
        ESP_LOGE(TAG, "SD card mount failed: %s", esp_err_to_name(err));
    }

    terminal_test_lock_give();
    return err;
}

esp_err_t sd_card_test_poll(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (!s_started || !sd_card_is_mounted()) {
        terminal_test_lock_give();
        return ESP_ERR_INVALID_STATE;
    }

    FILE *file = fopen(TEST_FILE, "w+");
    if (file == NULL) {
        ESP_LOGE(TAG, "Cannot open %s for write/read test", TEST_FILE);
        terminal_test_lock_give();
        return ESP_FAIL;
    }

    const long long stamp = (long long)esp_timer_get_time();
    const int written = fprintf(file, "ESP-IDF SD test: %lld us\n", stamp);
    const int flush_result = fflush(file);
    rewind(file);

    char line[80] = {0};
    char *read_result = fgets(line, sizeof(line), file);
    const int close_result = fclose(file);

    if (written <= 0 || flush_result != 0 || read_result == NULL ||
        close_result != 0) {
        ESP_LOGE(TAG, "SD card file round-trip failed");
        err = ESP_FAIL;
    } else {
        ESP_LOGI(TAG, "SD card read/write OK: %s", line);
        err = ESP_OK;
    }

    terminal_test_lock_give();
    return err;
}

esp_err_t sd_card_test_stop(void)
{
    esp_err_t err = terminal_test_lock_take();
    if (err != ESP_OK) return err;
    if (!s_started) {
        terminal_test_lock_give();
        return ESP_OK;
    }

    if (s_owns_mount) {
        err = sd_card_unmount();
    } else {
        err = ESP_OK;
    }

    if (err == ESP_OK) {
        s_started = false;
        s_owns_mount = false;
        ESP_LOGI(TAG, "SD card test stopped");
    }
    terminal_test_lock_give();
    return err;
}

bool sd_card_test_is_started(void)
{
    if (terminal_test_lock_take() != ESP_OK) return false;
    bool started = s_started;
    terminal_test_lock_give();
    return started;
}
