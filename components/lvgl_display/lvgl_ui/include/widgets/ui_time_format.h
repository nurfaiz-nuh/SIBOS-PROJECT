#ifndef LVGL_UI_TIME_FORMAT_H
#define LVGL_UI_TIME_FORMAT_H

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Return the global LVGL time display preference. */
bool ui_time_format_is_24_hour(void);

/** Set the global LVGL time display preference. */
void ui_time_format_set_24_hour(bool enabled);

/** Format a time according to the global preference. */
bool ui_time_format_format(char *buffer,
                           size_t buffer_size,
                           const struct tm *value,
                           bool include_seconds);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_TIME_FORMAT_H */
