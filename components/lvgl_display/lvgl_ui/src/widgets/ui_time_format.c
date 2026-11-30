#include "widgets/ui_time_format.h"

static bool s_use_24_hour_format;

bool ui_time_format_is_24_hour(void)
{
    return s_use_24_hour_format;
}

void ui_time_format_set_24_hour(bool enabled)
{
    s_use_24_hour_format = enabled;
}

bool ui_time_format_format(char *buffer,
                           size_t buffer_size,
                           const struct tm *value,
                           bool include_seconds)
{
    if (buffer == NULL || buffer_size == 0U) {
        return false;
    }

    buffer[0] = '\0';
    if (value == NULL) {
        return false;
    }

    const char *format;
    if (s_use_24_hour_format) {
        format = include_seconds ? "%H:%M:%S" : "%H:%M";
    } else {
        format = include_seconds ? "%I:%M:%S %p" : "%I:%M %p";
    }

    return strftime(buffer, buffer_size, format, value) > 0U;
}
