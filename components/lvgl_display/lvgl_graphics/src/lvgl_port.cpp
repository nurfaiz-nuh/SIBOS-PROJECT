#include <LovyanGFX.hpp>
#include "lvgl_port.hpp"
#include "lgfx_config.hpp"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <string.h>

static const char *TAG = "lvgl_port";

LGFX lcd;

static lvgl_port_perf_stats_t s_perf_stats;

#if CONFIG_LV_USE_PROFILER
namespace {

constexpr uint32_t LVGL_PROFILE_MAX_TASKS = 6;
constexpr uint32_t LVGL_PROFILE_MAX_DEPTH = 20;
constexpr uint32_t LVGL_PROFILE_MAX_AGGREGATES = 48;
constexpr uint32_t LVGL_PROFILE_TASK_NAME_LEN = 16;

struct lvgl_profile_frame_t {
    const char *tag;
    int64_t started_us;
    uint8_t core_mask;
};

struct lvgl_profile_task_t {
    TaskHandle_t handle;
    char name[LVGL_PROFILE_TASK_NAME_LEN];
    UBaseType_t priority;
    uint8_t core_mask;
    uint8_t depth;
    uint8_t max_depth;
    uint32_t stack_overflows;
    uint32_t unmatched_ends;
    lvgl_profile_frame_t frames[LVGL_PROFILE_MAX_DEPTH];
};

struct lvgl_profile_aggregate_t {
    TaskHandle_t handle;
    char task_name[LVGL_PROFILE_TASK_NAME_LEN];
    const char *tag;
    UBaseType_t priority;
    uint8_t core_mask;
    uint32_t calls;
    uint64_t total_us;
    uint64_t max_us;
};

struct lvgl_profile_task_summary_t {
    char name[LVGL_PROFILE_TASK_NAME_LEN];
    UBaseType_t priority;
    uint8_t core_mask;
    uint8_t max_depth;
    uint32_t stack_overflows;
    uint32_t unmatched_ends;
};

static portMUX_TYPE s_profile_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_profile_active;
static lvgl_profile_task_t s_profile_tasks[LVGL_PROFILE_MAX_TASKS];
static lvgl_profile_aggregate_t s_profile_aggregates[LVGL_PROFILE_MAX_AGGREGATES];

#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
constexpr UBaseType_t LVGL_PROFILE_MAX_RUNTIME_TASKS = 96;

struct lvgl_profile_runtime_start_t {
    TaskHandle_t handle;
    UBaseType_t task_number;
    UBaseType_t priority;
    configRUN_TIME_COUNTER_TYPE run_time;
    char name[LVGL_PROFILE_TASK_NAME_LEN];
};

/*
 * uxTaskGetSystemState() is used only twice per login (start/end). Keep both
 * snapshots in static memory so profiling does not allocate or use a large
 * stack frame while the display is active.
 */
static TaskStatus_t s_runtime_status[LVGL_PROFILE_MAX_RUNTIME_TASKS];
static lvgl_profile_runtime_start_t s_runtime_start[LVGL_PROFILE_MAX_RUNTIME_TASKS];
static UBaseType_t s_runtime_start_count;
static configRUN_TIME_COUNTER_TYPE s_runtime_start_total;
static bool s_runtime_start_valid;

static void lvgl_profile_copy_task_name(char *dest, const char *src);

static void lvgl_profile_runtime_reset(void)
{
    s_runtime_start_count = 0;
    s_runtime_start_total = 0;
    s_runtime_start_valid = false;

    if (uxTaskGetNumberOfTasks() > LVGL_PROFILE_MAX_RUNTIME_TASKS) {
        return;
    }

    const UBaseType_t count = uxTaskGetSystemState(
        s_runtime_status, LVGL_PROFILE_MAX_RUNTIME_TASKS,
        &s_runtime_start_total);
    if (count == 0 || count > LVGL_PROFILE_MAX_RUNTIME_TASKS) {
        return;
    }

    s_runtime_start_count = count;
    for (UBaseType_t i = 0; i < count; ++i) {
        lvgl_profile_runtime_start_t *dst = &s_runtime_start[i];
        const TaskStatus_t *src = &s_runtime_status[i];
        dst->handle = src->xHandle;
        dst->task_number = src->xTaskNumber;
        dst->priority = src->uxCurrentPriority;
        dst->run_time = src->ulRunTimeCounter;
        lvgl_profile_copy_task_name(dst->name, src->pcTaskName);
    }
    s_runtime_start_valid = true;
}

static void lvgl_profile_runtime_report(void)
{
    if (!s_runtime_start_valid) {
        ESP_LOGW(TAG, "LVGL task runtime stats unavailable at login start");
        return;
    }

    configRUN_TIME_COUNTER_TYPE end_total = 0;
    const UBaseType_t end_count = uxTaskGetSystemState(
        s_runtime_status, LVGL_PROFILE_MAX_RUNTIME_TASKS, &end_total);
    if (end_count == 0 || end_count > LVGL_PROFILE_MAX_RUNTIME_TASKS) {
        ESP_LOGW(TAG, "LVGL task runtime stats unavailable at login end");
        return;
    }
    const uint64_t elapsed_us =
        static_cast<uint64_t>(
            static_cast<configRUN_TIME_COUNTER_TYPE>(
                end_total - s_runtime_start_total));
    if (elapsed_us == 0U) {
        ESP_LOGW(TAG, "LVGL task runtime stats interval was zero");
        return;
    }

    uint32_t matched_tasks = 0;
    ESP_LOGI(TAG,
             "LVGL task runtime: interval=%llu us clock=ESP_TIMER (1 MHz); "
             "per-core and whole-device percentages follow",
             (unsigned long long)elapsed_us);

    for (UBaseType_t i = 0; i < s_runtime_start_count; ++i) {
        const lvgl_profile_runtime_start_t *start = &s_runtime_start[i];
        const TaskStatus_t *finish = nullptr;

        for (UBaseType_t j = 0; j < end_count; ++j) {
            if (s_runtime_status[j].xHandle == start->handle &&
                s_runtime_status[j].xTaskNumber == start->task_number) {
                finish = &s_runtime_status[j];
                break;
            }
        }
        if (finish == nullptr) {
            continue; /* Task ended during the measurement interval. */
        }

        const uint64_t task_run_us =
            static_cast<uint64_t>(
                static_cast<configRUN_TIME_COUNTER_TYPE>(
                    finish->ulRunTimeCounter - start->run_time));
        matched_tasks++;
        if (task_run_us < 5000U) {
            continue;
        }

        const uint64_t one_core_pct_x100 =
            (task_run_us * 10000ULL) / elapsed_us;
        const uint64_t all_cores_pct_x100 =
            (task_run_us * 10000ULL) /
            (elapsed_us * CONFIG_FREERTOS_NUMBER_OF_CORES);

        ESP_LOGI(TAG,
                 "LVGL task CPU: name=%s priority=%u run=%llu us "
                 "one_core_pct=%llu.%02llu whole_device_pct=%llu.%02llu",
                 start->name, (unsigned)start->priority,
                 (unsigned long long)task_run_us,
                 (unsigned long long)(one_core_pct_x100 / 100ULL),
                 (unsigned long long)(one_core_pct_x100 % 100ULL),
                 (unsigned long long)(all_cores_pct_x100 / 100ULL),
                 (unsigned long long)(all_cores_pct_x100 % 100ULL));
    }

    ESP_LOGI(TAG, "LVGL task runtime: matched=%lu start_tasks=%lu end_tasks=%lu",
             (unsigned long)matched_tasks,
             (unsigned long)s_runtime_start_count,
             (unsigned long)end_count);
}
#endif /* CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS */

static bool lvgl_profile_tag_selected(const char *tag)
{
    if (tag == nullptr) return false;

    return strcmp(tag, "lv_draw_dispatch") == 0 ||
           strcmp(tag, "lv_draw_dispatch_layer") == 0 ||
           strcmp(tag, "lv_draw_wait_for_finish") == 0 ||
           strcmp(tag, "wait_for_finish_cb") == 0 ||
           strcmp(tag, "SW_CUSTOM") == 0 ||
           strcmp(tag, "execute_drawing") == 0 ||
           strcmp(tag, "lv_display_refr_timer") == 0 ||
           strcmp(tag, "lv_obj_update_layout") == 0 ||
           strcmp(tag, "lv_obj_redraw") == 0 ||
           strcmp(tag, "layout") == 0 ||
           strncmp(tag, "lv_draw_sw_", 11) == 0 ||
           strncmp(tag, "refr_", 5) == 0;
}

static void lvgl_profile_copy_task_name(char *dest, const char *src)
{
    uint32_t i = 0;
    if (src != nullptr) {
        while (i + 1U < LVGL_PROFILE_TASK_NAME_LEN && src[i] != '\0') {
            dest[i] = src[i];
            ++i;
        }
    }
    dest[i] = '\0';
}

static lvgl_profile_task_t *lvgl_profile_find_task(TaskHandle_t handle)
{
    for (uint32_t i = 0; i < LVGL_PROFILE_MAX_TASKS; ++i) {
        if (s_profile_tasks[i].handle == handle) {
            return &s_profile_tasks[i];
        }
    }
    return nullptr;
}

static lvgl_profile_task_t *lvgl_profile_get_task(TaskHandle_t handle,
                                                   const char *name,
                                                   UBaseType_t priority)
{
    lvgl_profile_task_t *task = lvgl_profile_find_task(handle);
    if (task != nullptr) return task;

    for (uint32_t i = 0; i < LVGL_PROFILE_MAX_TASKS; ++i) {
        if (s_profile_tasks[i].handle == nullptr) {
            task = &s_profile_tasks[i];
            memset(task, 0, sizeof(*task));
            task->handle = handle;
            task->priority = priority;
            lvgl_profile_copy_task_name(task->name, name);
            return task;
        }
    }
    return nullptr;
}

static lvgl_profile_aggregate_t *lvgl_profile_get_aggregate(
    TaskHandle_t handle, const char *task_name, UBaseType_t priority,
    const char *tag)
{
    lvgl_profile_aggregate_t *available = nullptr;

    for (uint32_t i = 0; i < LVGL_PROFILE_MAX_AGGREGATES; ++i) {
        lvgl_profile_aggregate_t *item = &s_profile_aggregates[i];
        if (item->handle == handle && item->tag != nullptr &&
            strcmp(item->tag, tag) == 0) {
            return item;
        }
        if (available == nullptr && item->handle == nullptr) {
            available = item;
        }
    }

    if (available != nullptr) {
        memset(available, 0, sizeof(*available));
        available->handle = handle;
        available->priority = priority;
        available->tag = tag;
        lvgl_profile_copy_task_name(available->task_name, task_name);
    }
    return available;
}

} // namespace

extern "C" void lvgl_port_profile_scope_begin(const char *tag)
{
    if (!s_profile_active || !lvgl_profile_tag_selected(tag)) return;

    TaskHandle_t handle = xTaskGetCurrentTaskHandle();
    const int64_t now_us = esp_timer_get_time();
    const BaseType_t core = xPortGetCoreID();
    const UBaseType_t priority = uxTaskPriorityGet(handle);
    const char *task_name = pcTaskGetName(handle);
    const uint8_t core_bit = (core >= 0 && core < 8)
                                 ? static_cast<uint8_t>(1U << core)
                                 : 0U;

    portENTER_CRITICAL(&s_profile_mux);
    if (s_profile_active) {
        lvgl_profile_task_t *task =
            lvgl_profile_get_task(handle, task_name, priority);
        if (task != nullptr) {
            task->core_mask |= core_bit;
            if (task->depth < LVGL_PROFILE_MAX_DEPTH) {
                lvgl_profile_frame_t *frame = &task->frames[task->depth++];
                frame->tag = tag;
                frame->started_us = now_us;
                frame->core_mask = core_bit;
                if (task->depth > task->max_depth) {
                    task->max_depth = task->depth;
                }
            } else {
                task->stack_overflows++;
            }
        }
    }
    portEXIT_CRITICAL(&s_profile_mux);
}

extern "C" void lvgl_port_profile_scope_end(const char *tag)
{
    if (!s_profile_active || !lvgl_profile_tag_selected(tag)) return;

    TaskHandle_t handle = xTaskGetCurrentTaskHandle();
    const int64_t now_us = esp_timer_get_time();
    const BaseType_t core = xPortGetCoreID();
    const uint8_t core_bit = (core >= 0 && core < 8)
                                 ? static_cast<uint8_t>(1U << core)
                                 : 0U;

    portENTER_CRITICAL(&s_profile_mux);
    if (s_profile_active) {
        lvgl_profile_task_t *task = lvgl_profile_find_task(handle);
        if (task == nullptr || task->depth == 0U) {
            if (task != nullptr) task->unmatched_ends++;
        } else {
            lvgl_profile_frame_t *frame = &task->frames[task->depth - 1U];
            if (strcmp(frame->tag, tag) != 0) {
                task->unmatched_ends++;
            } else {
                const uint64_t elapsed_us =
                    now_us > frame->started_us
                        ? static_cast<uint64_t>(now_us - frame->started_us)
                        : 0U;
                const uint8_t scope_core_mask = frame->core_mask | core_bit;
                task->core_mask |= core_bit;
                task->depth--;

                lvgl_profile_aggregate_t *aggregate =
                    lvgl_profile_get_aggregate(handle, task->name,
                                               task->priority, tag);
                if (aggregate != nullptr) {
                    aggregate->calls++;
                    aggregate->total_us += elapsed_us;
                    aggregate->core_mask |= scope_core_mask;
                    if (elapsed_us > aggregate->max_us) {
                        aggregate->max_us = elapsed_us;
                    }
                }
            }
        }
    }
    portEXIT_CRITICAL(&s_profile_mux);
}
#endif // CONFIG_LV_USE_PROFILER

void lvgl_port_perf_reset(void)
{
    s_perf_stats = {};
}

void lvgl_port_perf_get_stats(lvgl_port_perf_stats_t *stats)
{
    if (stats != nullptr) {
        *stats = s_perf_stats;
    }
}

void lvgl_port_profile_reset(void)
{
#if CONFIG_LV_USE_PROFILER
    portENTER_CRITICAL(&s_profile_mux);
    memset(s_profile_tasks, 0, sizeof(s_profile_tasks));
    memset(s_profile_aggregates, 0, sizeof(s_profile_aggregates));
    s_profile_active = false;
    portEXIT_CRITICAL(&s_profile_mux);
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    lvgl_profile_runtime_reset();
#endif
    portENTER_CRITICAL(&s_profile_mux);
    s_profile_active = true;
    portEXIT_CRITICAL(&s_profile_mux);
#endif
}

void lvgl_port_profile_report(void)
{
#if CONFIG_LV_USE_PROFILER
    lvgl_profile_task_summary_t task_summaries[LVGL_PROFILE_MAX_TASKS] = {};
    lvgl_profile_aggregate_t aggregates[LVGL_PROFILE_MAX_AGGREGATES] = {};

    portENTER_CRITICAL(&s_profile_mux);
    s_profile_active = false;

    for (uint32_t i = 0; i < LVGL_PROFILE_MAX_TASKS; ++i) {
        const lvgl_profile_task_t *src = &s_profile_tasks[i];
        if (src->handle == nullptr) continue;

        lvgl_profile_task_summary_t *dst = &task_summaries[i];
        lvgl_profile_copy_task_name(dst->name, src->name);
        dst->priority = src->priority;
        dst->core_mask = src->core_mask;
        dst->max_depth = src->max_depth;
        dst->stack_overflows = src->stack_overflows;
        dst->unmatched_ends = src->unmatched_ends;
    }

    memcpy(aggregates, s_profile_aggregates, sizeof(aggregates));
    portEXIT_CRITICAL(&s_profile_mux);

#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    lvgl_profile_runtime_report();
#endif

    ESP_LOGI(TAG, "LVGL draw profiler: inclusive scope times; nested scopes overlap");
    for (uint32_t i = 0; i < LVGL_PROFILE_MAX_TASKS; ++i) {
        const lvgl_profile_task_summary_t *task = &task_summaries[i];
        if (task->name[0] == '\0') continue;

        ESP_LOGI(TAG,
                 "LVGL profile task: name=%s priority=%u core_mask=0x%02x "
                 "max_depth=%u stack_overflows=%lu unmatched_ends=%lu",
                 task->name, (unsigned)task->priority,
                 (unsigned)task->core_mask, (unsigned)task->max_depth,
                 (unsigned long)task->stack_overflows,
                 (unsigned long)task->unmatched_ends);
    }

    for (uint32_t i = 0; i < LVGL_PROFILE_MAX_AGGREGATES; ++i) {
        const lvgl_profile_aggregate_t *item = &aggregates[i];
        if (item->handle == nullptr || item->tag == nullptr || item->calls == 0U) {
            continue;
        }

        ESP_LOGI(TAG,
                 "LVGL profile scope: task=%s priority=%u core_mask=0x%02x "
                 "tag=%s calls=%lu total=%llu ms max=%llu us",
                 item->task_name, (unsigned)item->priority,
                 (unsigned)item->core_mask, item->tag,
                 (unsigned long)item->calls,
                 (unsigned long long)(item->total_us / 1000ULL),
                 (unsigned long long)item->max_us);
    }
#else
    ESP_LOGW(TAG, "LVGL profiler unavailable: CONFIG_LV_USE_PROFILER is disabled");
#endif
}

#if CONFIG_DISPLAY_PORT_COLOR_CALIBRATION_ENABLE && \
    ((CONFIG_DISPLAY_PORT_COLOR_RED_GAIN != 100) || \
     (CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN != 100) || \
     (CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN != 100))
#define DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE 1
#else
#define DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE 0
#endif

namespace {

constexpr uint32_t COLOR_CALIBRATION_CHUNK_PIXELS = 2048;

#if CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH

// LVGL's RGB888 pixels are stored B,G,R. Repack them explicitly into the
// ILI9341's RGB666 wire order: R,G,B, with the unused low two bits cleared.
// This deliberately bypasses LovyanGFX's automatic RGB888 source conversion
// so the controller receives an unambiguous three-byte pixel stream.
alignas(4) static uint8_t s_rgb666_chunk[COLOR_CALIBRATION_CHUNK_PIXELS * 3];

#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
static uint8_t s_red_lut[256];
static uint8_t s_green_lut[256];
static uint8_t s_blue_lut[256];

static void build_channel_lut(uint8_t *lut, uint32_t channel_max,
                              uint32_t gain_percent)
{
    for (uint32_t input = 0; input <= channel_max; ++input) {
        uint32_t output = (input * gain_percent + 50U) / 100U;
        if (output > channel_max) {
            output = channel_max;
        }
        lut[input] = static_cast<uint8_t>(output);
    }
}

static void initialize_color_calibration(void)
{
    build_channel_lut(s_red_lut, 255U, CONFIG_DISPLAY_PORT_COLOR_RED_GAIN);
    build_channel_lut(s_green_lut, 255U, CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN);
    build_channel_lut(s_blue_lut, 255U, CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN);
}
#endif

static inline void convert_rgb888_bgr_to_ili9341_rgb666(const uint8_t *source,
                                                        uint8_t *dest)
{
#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
    const uint8_t red = s_red_lut[source[2]];
    const uint8_t green = s_green_lut[source[1]];
    const uint8_t blue = s_blue_lut[source[0]];
#else
    const uint8_t red = source[2];
    const uint8_t green = source[1];
    const uint8_t blue = source[0];
#endif

    // ILI9341 COLMOD 0x66 uses the upper six bits of each RGB byte.
    dest[0] = red & 0xFCU;
    dest[1] = green & 0xFCU;
    dest[2] = blue & 0xFCU;
}

#else

#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
// Keep the LVGL-owned RGB565_SWAPPED draw buffer untouched. This temporary
// chunk preserves the original byte-swapped format expected by LovyanGFX.
alignas(4) static uint16_t s_color_calibration_chunk[COLOR_CALIBRATION_CHUNK_PIXELS];

static uint8_t s_red_lut[32];
static uint8_t s_green_lut[64];
static uint8_t s_blue_lut[32];

static void build_channel_lut(uint8_t *lut, uint8_t channel_max,
                              uint32_t gain_percent)
{
    for (uint32_t input = 0; input <= channel_max; ++input) {
        uint32_t output = (input * gain_percent + 50U) / 100U;
        if (output > channel_max) {
            output = channel_max;
        }
        lut[input] = static_cast<uint8_t>(output);
    }
}

static void initialize_color_calibration(void)
{
    build_channel_lut(s_red_lut, 31U, CONFIG_DISPLAY_PORT_COLOR_RED_GAIN);
    build_channel_lut(s_green_lut, 63U, CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN);
    build_channel_lut(s_blue_lut, 31U, CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN);
}

static inline uint16_t calibrate_rgb565_swapped(uint16_t pixel_swapped)
{
    // LVGL stores RGB565_SWAPPED as the byte-swapped form of native RGB565.
    // Convert only the temporary value to native bit positions for channel
    // extraction, then restore the swapped layout expected by LovyanGFX.
    const uint16_t native = lv_color_swap_16(pixel_swapped);

    const uint8_t red = static_cast<uint8_t>((native >> 11) & 0x1FU);
    const uint8_t green = static_cast<uint8_t>((native >> 5) & 0x3FU);
    const uint8_t blue = static_cast<uint8_t>(native & 0x1FU);

    const uint16_t corrected =
        (static_cast<uint16_t>(s_red_lut[red]) << 11) |
        (static_cast<uint16_t>(s_green_lut[green]) << 5) |
        static_cast<uint16_t>(s_blue_lut[blue]);

    return lv_color_swap_16(corrected);
}
#endif // DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE

#endif // CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH

} // namespace

// FPS cap for legacy mode (~13 FPS = ~77ms per frame)
#if CONFIG_DISPLAY_PORT_LEGACY_FPS_CAP
static uint32_t s_last_flush_time = 0;
static const uint32_t LEGACY_MIN_FLUSH_INTERVAL_MS = 77;  // ~13 FPS
#endif

// Flush callback: transfer the LVGL draw buffer through LovyanGFX.
static void my_disp_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    const uint32_t w = static_cast<uint32_t>(area->x2 - area->x1 + 1);
    const uint32_t h = static_cast<uint32_t>(area->y2 - area->y1 + 1);
    const uint32_t pixel_count = w * h;
    const int64_t flush_started_us = esp_timer_get_time();
    int64_t convert_elapsed_us = 0;
    int64_t write_elapsed_us = 0;

    lcd.startWrite();
    lcd.setAddrWindow(area->x1, area->y1, w, h);
    const int64_t setup_elapsed_us =
        esp_timer_get_time() - flush_started_us;

#if CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH

    const uint8_t *source = px_map;

    // Convert in bounded chunks so full-frame flushes never need a second
    // full-screen framebuffer. The temporary bytes already match the panel
    // transfer format, so swap=false requests a direct three-byte copy.
    for (uint32_t offset = 0; offset < pixel_count;) {
        uint32_t chunk_count = pixel_count - offset;
        if (chunk_count > COLOR_CALIBRATION_CHUNK_PIXELS) {
            chunk_count = COLOR_CALIBRATION_CHUNK_PIXELS;
        }

        const int64_t convert_started_us = esp_timer_get_time();
        for (uint32_t i = 0; i < chunk_count; ++i) {
            convert_rgb888_bgr_to_ili9341_rgb666(
                source + ((offset + i) * 3U),
                s_rgb666_chunk + (i * 3U));
        }
        convert_elapsed_us += esp_timer_get_time() - convert_started_us;

        // s_rgb666_chunk is R,G,B in memory and matches LovyanGFX's
        // rgb888_3Byte destination representation. No channel conversion
        // is requested here; the bytes go to the ILI9341 in RGB666 mode.
        const int64_t write_started_us = esp_timer_get_time();
        lcd.writePixels(static_cast<const void *>(s_rgb666_chunk),
                        chunk_count, false);
        write_elapsed_us += esp_timer_get_time() - write_started_us;
        offset += chunk_count;
    }

#else

#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
    const uint16_t *source = reinterpret_cast<const uint16_t *>(px_map);

    // Process bounded chunks so calibration supports both partial and
    // legacy full-frame flushes without another full-screen allocation.
    for (uint32_t offset = 0; offset < pixel_count;) {
        uint32_t chunk_count = pixel_count - offset;
        if (chunk_count > COLOR_CALIBRATION_CHUNK_PIXELS) {
            chunk_count = COLOR_CALIBRATION_CHUNK_PIXELS;
        }

        const int64_t convert_started_us = esp_timer_get_time();
        for (uint32_t i = 0; i < chunk_count; ++i) {
            s_color_calibration_chunk[i] =
                calibrate_rgb565_swapped(source[offset + i]);
        }
        convert_elapsed_us += esp_timer_get_time() - convert_started_us;

        const int64_t write_started_us = esp_timer_get_time();
        lcd.writePixels(s_color_calibration_chunk, chunk_count);
        write_elapsed_us += esp_timer_get_time() - write_started_us;
        offset += chunk_count;
    }
#else
    const int64_t write_started_us = esp_timer_get_time();
    lcd.writePixels(reinterpret_cast<uint16_t *>(px_map), pixel_count);
    write_elapsed_us += esp_timer_get_time() - write_started_us;
#endif

#endif // CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH

    const int64_t end_write_started_us = esp_timer_get_time();
    lcd.endWrite();
    const int64_t end_write_elapsed_us =
        esp_timer_get_time() - end_write_started_us;
    const int64_t flush_elapsed_us =
        esp_timer_get_time() - flush_started_us;

    s_perf_stats.flush_count++;
    s_perf_stats.flush_pixels += pixel_count;

    const uint32_t full_screen_pixels =
        CONFIG_DISPLAY_PORT_H_RES * CONFIG_DISPLAY_PORT_V_RES;
    if (w >= CONFIG_DISPLAY_PORT_H_RES &&
        h >= CONFIG_DISPLAY_PORT_V_RES) {
        s_perf_stats.flush_full_screen_count++;
    }
    if (pixel_count >= (full_screen_pixels / 2U)) {
        s_perf_stats.flush_large_area_count++;
    }
    if (pixel_count > s_perf_stats.flush_max_area_pixels) {
        s_perf_stats.flush_max_area_pixels = pixel_count;
        s_perf_stats.flush_max_area_width = w;
        s_perf_stats.flush_max_area_height = h;
    }

    s_perf_stats.flush_total_us += (uint64_t)flush_elapsed_us;
    s_perf_stats.convert_total_us += (uint64_t)convert_elapsed_us;
    s_perf_stats.write_total_us += (uint64_t)write_elapsed_us;
    s_perf_stats.end_write_total_us += (uint64_t)end_write_elapsed_us;
    if ((uint64_t)flush_elapsed_us > s_perf_stats.flush_max_us) {
        s_perf_stats.flush_max_us = (uint64_t)flush_elapsed_us;
    }

    if (flush_elapsed_us >= 20000) {
        ESP_LOGW(TAG,
                 "Slow LCD flush: %lld ms area=(%d,%d %ux%u) pixels=%lu "
                 "setup=%lld us convert=%lld us write=%lld us end=%lld us",
                 (long long)(flush_elapsed_us / 1000LL),
                 (int)area->x1, (int)area->y1,
                 (unsigned)w, (unsigned)h,
                 (unsigned long)pixel_count,
                 (long long)setup_elapsed_us,
                 (long long)convert_elapsed_us,
                 (long long)write_elapsed_us,
                 (long long)end_write_elapsed_us);
    }

#if CONFIG_DISPLAY_PORT_LEGACY_FPS_CAP
    // Cap framerate to ~13 FPS to mimic old test-lvgl baseline
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
    uint32_t elapsed = now - s_last_flush_time;
    if (elapsed < LEGACY_MIN_FLUSH_INTERVAL_MS) {
        vTaskDelay(pdMS_TO_TICKS(LEGACY_MIN_FLUSH_INTERVAL_MS - elapsed));
    }
    s_last_flush_time = xTaskGetTickCount() * portTICK_PERIOD_MS;
#endif

    lv_display_flush_ready(disp);
}

// Touchpad callback: Read coordinates of XPT2046 from LovyanGFX
static void my_touchpad_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    uint_fast16_t touchX, touchY;
    const int64_t touch_started_us = esp_timer_get_time();
    bool touched = lcd.getTouch(&touchX, &touchY);
    const int64_t touch_elapsed_us =
        esp_timer_get_time() - touch_started_us;

    s_perf_stats.touch_read_count++;
    s_perf_stats.touch_total_us += (uint64_t)touch_elapsed_us;
    if ((uint64_t)touch_elapsed_us > s_perf_stats.touch_max_us) {
        s_perf_stats.touch_max_us = (uint64_t)touch_elapsed_us;
    }

    if (touch_elapsed_us >= 20000) {
        ESP_LOGW(TAG, "Slow XPT2046 touch read: %lld us",
                 (long long)touch_elapsed_us);
    }

    if (!touched) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    // Pass coordinates straight through to LVGL.
    // LGFX's getTouch() already applies TOUCH_ROT internally (via
    // convertRawXY), so coordinates arrive aligned with the panel's
    // display orientation. LVGL then applies its own display rotation
    // (lv_display_set_rotation) in indev_pointer_proc.
    data->state = LV_INDEV_STATE_PRESSED;
    data->point.x = touchX;
    data->point.y = touchY;
    ESP_LOGD(TAG, "Touch: (%u, %u)", touchX, touchY);
}

void lvgl_port_register_disp_flush(lv_display_t *disp)
{
    lv_display_set_flush_cb(disp, my_disp_flush);
}

void lcd_init(void)
{
    lcd.init();

#if CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    // ILI9341 18-bit mode uses three RGB bytes per pixel (COLMOD 0x66).
    // LovyanGFX uses its 24-bit / three-byte output representation for this
    // controller mode; the flush callback supplies RGB666-aligned channel
    // bytes directly.
    lcd.setColorDepth(24);
#else
    lcd.setColorDepth(16);
#endif

#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
    initialize_color_calibration();
#if CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    ESP_LOGI(TAG, "RGB888 -> ILI9341 RGB666 calibration enabled (R=%d%%, G=%d%%, B=%d%%)",
             CONFIG_DISPLAY_PORT_COLOR_RED_GAIN,
             CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN,
             CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN);
#else
    ESP_LOGI(TAG, "RGB565 calibration enabled (R=%d%%, G=%d%%, B=%d%%)",
             CONFIG_DISPLAY_PORT_COLOR_RED_GAIN,
             CONFIG_DISPLAY_PORT_COLOR_GREEN_GAIN,
             CONFIG_DISPLAY_PORT_COLOR_BLUE_GAIN);
#endif
#elif CONFIG_DISPLAY_PORT_COLOR_CALIBRATION_ENABLE
    ESP_LOGI(TAG, "Color calibration enabled with identity gains; pixel path remains unmodified");
#endif

#if CONFIG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    ESP_LOGI(TAG, "ILI9341 pixel output: RGB666 (3 bytes/pixel), direct RGB byte order");
#endif
}

lv_indev_t *lvgl_port_register_touchpad(void)
{
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, my_touchpad_read);
    return indev;
}
