#include "terminal_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_log_write.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static terminal_log_entry_t s_entries[TERMINAL_LOG_ENTRY_CAPACITY];
static size_t s_write_index;
static size_t s_entry_count;
static uint32_t s_next_sequence = 1U;
static uint32_t s_boot_id;
static bool s_initialized;
static vprintf_like_t s_previous_vprintf;
static portMUX_TYPE s_log_lock = portMUX_INITIALIZER_UNLOCKED;

static size_t strip_ansi_and_controls(const char *source,
                                      char *destination,
                                      size_t destination_size)
{
    size_t written = 0U;
    if (source == NULL || destination == NULL || destination_size == 0U) {
        return 0U;
    }

    for (size_t index = 0U; source[index] != '\0'; ++index) {
        const unsigned char value = (unsigned char)source[index];
        if (value == 0x1BU && source[index + 1U] == '[') {
            index += 2U;
            while (source[index] != '\0') {
                const unsigned char code = (unsigned char)source[index];
                if (code >= 0x40U && code <= 0x7EU) {
                    break;
                }
                ++index;
            }
            continue;
        }
        if (value == '\r') {
            continue;
        }
        if (value < 0x20U && value != '\n' && value != '\t') {
            continue;
        }
        if (written + 1U >= destination_size) {
            break;
        }
        destination[written++] = (char)value;
    }

    while (written > 0U &&
           (destination[written - 1U] == '\n' ||
            destination[written - 1U] == '\t' ||
            destination[written - 1U] == ' ')) {
        --written;
    }
    destination[written] = '\0';
    return written;
}

static char detect_log_level(const char *text)
{
    if (text == NULL) {
        return '\0';
    }

    while (*text == ' ' || *text == '\t' || *text == '\n') {
        ++text;
    }

    const char level = *text;
    if ((level == 'I' || level == 'W' || level == 'E') &&
        (text[1] == ' ' || text[1] == '(')) {
        return level;
    }
    return '\0';
}

static void capture_formatted_log(const char *formatted)
{
    char clean[TERMINAL_LOG_ENTRY_TEXT_MAX];
    (void)strip_ansi_and_controls(formatted, clean, sizeof(clean));
    const char level = detect_log_level(clean);
    if (level == '\0' || clean[0] == '\0') {
        return;
    }

    const uint32_t timestamp_ms =
        (uint32_t)(esp_timer_get_time() / 1000LL);

    portENTER_CRITICAL(&s_log_lock);
    terminal_log_entry_t *entry = &s_entries[s_write_index];
    entry->sequence = s_next_sequence++;
    if (s_next_sequence == 0U) {
        s_next_sequence = 1U;
    }
    entry->timestamp_ms = timestamp_ms;
    entry->level = level;
    (void)strlcpy(entry->text, clean, sizeof(entry->text));

    s_write_index = (s_write_index + 1U) % TERMINAL_LOG_ENTRY_CAPACITY;
    if (s_entry_count < TERMINAL_LOG_ENTRY_CAPACITY) {
        ++s_entry_count;
    }
    portEXIT_CRITICAL(&s_log_lock);
}

static int terminal_log_vprintf(const char *format, va_list args)
{
    char formatted[TERMINAL_LOG_ENTRY_TEXT_MAX + 64U];
    va_list capture_args;
    va_copy(capture_args, args);
    (void)vsnprintf(formatted, sizeof(formatted), format, capture_args);
    va_end(capture_args);

    capture_formatted_log(formatted);

    vprintf_like_t previous = s_previous_vprintf;
    if (previous == NULL || previous == terminal_log_vprintf) {
        return vprintf(format, args);
    }

    va_list forward_args;
    va_copy(forward_args, args);
    const int result = previous(format, forward_args);
    va_end(forward_args);
    return result;
}

esp_err_t terminal_log_capture_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    s_boot_id = esp_random() ^ (uint32_t)esp_timer_get_time();
    if (s_boot_id == 0U) {
        s_boot_id = 1U;
    }

    s_previous_vprintf = esp_log_set_vprintf(terminal_log_vprintf);
    if (s_previous_vprintf == NULL) {
        /* The standard output path is the fallback if no previous callback
         * was installed by the platform. */
        s_previous_vprintf = vprintf;
    }
    s_initialized = true;
    return ESP_OK;
}

uint32_t terminal_log_boot_id(void)
{
    return s_boot_id;
}

esp_err_t terminal_log_read_since(uint32_t after_sequence,
                                  terminal_log_entry_t *entries,
                                  size_t capacity,
                                  size_t *count,
                                  uint32_t *latest_sequence,
                                  bool *dropped)
{
    if (entries == NULL || capacity == 0U || count == NULL ||
        latest_sequence == NULL || dropped == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    *count = 0U;
    *latest_sequence = 0U;
    *dropped = false;

    portENTER_CRITICAL(&s_log_lock);
    if (!s_initialized) {
        portEXIT_CRITICAL(&s_log_lock);
        return ESP_ERR_INVALID_STATE;
    }

    *latest_sequence = (s_next_sequence == 1U) ? UINT32_MAX : (s_next_sequence - 1U);
    if (s_entry_count == 0U) {
        portEXIT_CRITICAL(&s_log_lock);
        return ESP_OK;
    }

    const size_t oldest_index =
        (s_write_index + TERMINAL_LOG_ENTRY_CAPACITY - s_entry_count) %
        TERMINAL_LOG_ENTRY_CAPACITY;
    const uint32_t oldest_sequence = s_entries[oldest_index].sequence;

    size_t start_offset = 0U;
    if (after_sequence == 0U) {
        if (s_entry_count > capacity) {
            start_offset = s_entry_count - capacity;
            *dropped = true;
        }
    } else if (after_sequence < oldest_sequence &&
               (oldest_sequence - after_sequence) > 1U) {
        *dropped = true;
    } else if (after_sequence >= *latest_sequence) {
        portEXIT_CRITICAL(&s_log_lock);
        return ESP_OK;
    } else {
        while (start_offset < s_entry_count) {
            const size_t index =
                (oldest_index + start_offset) % TERMINAL_LOG_ENTRY_CAPACITY;
            if (s_entries[index].sequence > after_sequence) {
                break;
            }
            ++start_offset;
        }
    }

    for (size_t offset = start_offset;
         offset < s_entry_count && *count < capacity;
         ++offset) {
        const size_t index =
            (oldest_index + offset) % TERMINAL_LOG_ENTRY_CAPACITY;
        entries[*count] = s_entries[index];
        ++(*count);
    }
    portEXIT_CRITICAL(&s_log_lock);
    return ESP_OK;
}
