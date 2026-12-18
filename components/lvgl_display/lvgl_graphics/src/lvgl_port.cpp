#include "project_config.h"
#include <LovyanGFX.hpp>
#include "lvgl_port.hpp"
#include "lgfx_config.hpp"
#include "core/lv_obj_class_private.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <string.h>
#include <stdio.h>
#include <atomic>

static const char *TAG = "lvgl_port";

LGFX lcd;

static lvgl_port_perf_stats_t s_perf_stats;

static bool s_display_power_save;
static std::atomic<bool> s_touch_enabled{true};
static bool s_lcd_backlight_gpio_ready;

/* BOARD_LCD_BL is active-high on the current board: HIGH = backlight ON. */
static esp_err_t lcd_backlight_gpio_init(void)
{
    gpio_config_t config = {};
    config.pin_bit_mask = 1ULL << static_cast<uint32_t>(BOARD_LCD_BL);
    config.mode = GPIO_MODE_OUTPUT;
    config.pull_up_en = GPIO_PULLUP_DISABLE;
    config.pull_down_en = GPIO_PULLDOWN_DISABLE;
    config.intr_type = GPIO_INTR_DISABLE;

    esp_err_t error = gpio_config(&config);
    if (error != ESP_OK) {
        return error;
    }

    s_lcd_backlight_gpio_ready = true;
    error = gpio_set_level(BOARD_LCD_BL, 0);
    if (error != ESP_OK) {
        s_lcd_backlight_gpio_ready = false;
    }
    return error;
}

static esp_err_t lcd_backlight_set(bool enabled)
{
    if (!s_lcd_backlight_gpio_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    return gpio_set_level(BOARD_LCD_BL, enabled ? 1 : 0);
}

/*
 * LVGL 9.6 keeps 32 invalid areas and replaces them with a full-screen area
 * when another non-contained area arrives. Observe invalidations through the
 * display event API and close each sample only after LV_EVENT_REFR_READY.
 */
constexpr uint32_t LVGL_INV_DIAG_CAPACITY = 32U;

struct lvgl_invalidation_window_t {
    uint32_t request_count;
    uint32_t distinct_count;
    uint32_t stored_count;
    uint64_t requested_pixels;
    uint64_t noncontained_pixels;
    uint32_t max_event_width;
    uint32_t max_event_height;
    uint64_t max_event_pixels;
    lv_area_t stored_areas[LVGL_INV_DIAG_CAPACITY];
    lv_area_t bounds;
    bool bounds_valid;
    bool overflowed;
};

struct lvgl_invalidation_totals_t {
    uint64_t refresh_count;
    uint64_t request_count;
    uint64_t distinct_count;
    uint64_t requested_pixels;
    uint64_t noncontained_pixels;
    uint64_t overflow_frames;
    uint32_t max_requests_per_refresh;
    uint32_t max_distinct_per_refresh;
    uint32_t max_event_width;
    uint32_t max_event_height;
    uint64_t max_event_pixels;
    uint64_t max_union_pixels;
    uint32_t max_bounds_width;
    uint32_t max_bounds_height;
    uint64_t max_bounds_pixels;
};

static lvgl_invalidation_window_t s_invalidation_window;
static lvgl_invalidation_totals_t s_invalidation_totals;

static uint64_t lvgl_port_area_pixels(const lv_area_t *area)
{
    if (area == nullptr) return 0U;

    const int32_t width = lv_area_get_width(area);
    const int32_t height = lv_area_get_height(area);
    if (width <= 0 || height <= 0) return 0U;

    return static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
}

static void lvgl_port_extend_invalidation_bounds(const lv_area_t *area)
{
    if (area == nullptr) return;

    if (!s_invalidation_window.bounds_valid) {
        s_invalidation_window.bounds = *area;
        s_invalidation_window.bounds_valid = true;
        return;
    }

    if (area->x1 < s_invalidation_window.bounds.x1)
        s_invalidation_window.bounds.x1 = area->x1;
    if (area->y1 < s_invalidation_window.bounds.y1)
        s_invalidation_window.bounds.y1 = area->y1;
    if (area->x2 > s_invalidation_window.bounds.x2)
        s_invalidation_window.bounds.x2 = area->x2;
    if (area->y2 > s_invalidation_window.bounds.y2)
        s_invalidation_window.bounds.y2 = area->y2;
}

/* Exact rectangle-union coverage for the stored, containment-filtered areas. */
static uint64_t lvgl_port_invalidation_union_pixels(void)
{
    const lv_display_t *disp = lv_display_get_default();
    if (disp == nullptr || s_invalidation_window.stored_count == 0U) return 0U;

    const int32_t hor_res = lv_display_get_horizontal_resolution(disp);
    const int32_t ver_res = lv_display_get_vertical_resolution(disp);
    if (hor_res <= 0 || ver_res <= 0) return 0U;

    lv_area_t clipped[LVGL_INV_DIAG_CAPACITY];
    int32_t y_edges[LVGL_INV_DIAG_CAPACITY * 2U];
    uint32_t clipped_count = 0U;
    uint32_t edge_count = 0U;

    for (uint32_t i = 0U; i < s_invalidation_window.stored_count; ++i) {
        lv_area_t area = s_invalidation_window.stored_areas[i];
        if (area.x1 < 0) area.x1 = 0;
        if (area.y1 < 0) area.y1 = 0;
        if (area.x2 >= hor_res) area.x2 = hor_res - 1;
        if (area.y2 >= ver_res) area.y2 = ver_res - 1;
        if (area.x1 > area.x2 || area.y1 > area.y2) continue;

        clipped[clipped_count++] = area;
        y_edges[edge_count++] = area.y1;
        y_edges[edge_count++] = area.y2 + 1;
    }

    /* Insertion-sort and compact the y coordinates into unique band edges. */
    for (uint32_t i = 1U; i < edge_count; ++i) {
        const int32_t value = y_edges[i];
        uint32_t j = i;
        while (j > 0U && y_edges[j - 1U] > value) {
            y_edges[j] = y_edges[j - 1U];
            --j;
        }
        y_edges[j] = value;
    }

    uint32_t unique_edges = 0U;
    for (uint32_t i = 0U; i < edge_count; ++i) {
        if (unique_edges == 0U || y_edges[i] != y_edges[unique_edges - 1U]) {
            y_edges[unique_edges++] = y_edges[i];
        }
    }

    struct x_interval_t {
        int32_t first;
        int32_t end_exclusive;
    };

    uint64_t union_pixels = 0U;
    for (uint32_t band = 0U; band + 1U < unique_edges; ++band) {
        const int32_t y1 = y_edges[band];
        const int32_t y2 = y_edges[band + 1U];
        if (y2 <= y1) continue;

        x_interval_t intervals[LVGL_INV_DIAG_CAPACITY];
        uint32_t interval_count = 0U;
        for (uint32_t i = 0U; i < clipped_count; ++i) {
            const lv_area_t *area = &clipped[i];
            if (area->y1 <= y1 && area->y2 + 1 >= y2) {
                intervals[interval_count++] = {area->x1, area->x2 + 1};
            }
        }

        for (uint32_t i = 1U; i < interval_count; ++i) {
            const x_interval_t value = intervals[i];
            uint32_t j = i;
            while (j > 0U && intervals[j - 1U].first > value.first) {
                intervals[j] = intervals[j - 1U];
                --j;
            }
            intervals[j] = value;
        }

        if (interval_count == 0U) continue;

        int32_t merged_first = intervals[0].first;
        int32_t merged_end = intervals[0].end_exclusive;
        uint64_t covered_width = 0U;
        for (uint32_t i = 1U; i < interval_count; ++i) {
            if (intervals[i].first <= merged_end) {
                if (intervals[i].end_exclusive > merged_end)
                    merged_end = intervals[i].end_exclusive;
            }
            else {
                covered_width += static_cast<uint64_t>(merged_end - merged_first);
                merged_first = intervals[i].first;
                merged_end = intervals[i].end_exclusive;
            }
        }
        covered_width += static_cast<uint64_t>(merged_end - merged_first);
        union_pixels += covered_width * static_cast<uint64_t>(y2 - y1);
    }

    return union_pixels;
}

static void lvgl_port_finish_invalidation_frame(void)
{
    s_invalidation_totals.refresh_count++;
    s_invalidation_totals.request_count += s_invalidation_window.request_count;
    s_invalidation_totals.distinct_count += s_invalidation_window.distinct_count;
    s_invalidation_totals.requested_pixels += s_invalidation_window.requested_pixels;
    s_invalidation_totals.noncontained_pixels +=
        s_invalidation_window.noncontained_pixels;

    if (s_invalidation_window.request_count >
        s_invalidation_totals.max_requests_per_refresh) {
        s_invalidation_totals.max_requests_per_refresh =
            s_invalidation_window.request_count;
    }
    if (s_invalidation_window.distinct_count >
        s_invalidation_totals.max_distinct_per_refresh) {
        s_invalidation_totals.max_distinct_per_refresh =
            s_invalidation_window.distinct_count;
    }
    if (s_invalidation_window.overflowed) {
        s_invalidation_totals.overflow_frames++;
    }
    if (s_invalidation_window.max_event_pixels >
        s_invalidation_totals.max_event_pixels) {
        s_invalidation_totals.max_event_pixels =
            s_invalidation_window.max_event_pixels;
        s_invalidation_totals.max_event_width =
            s_invalidation_window.max_event_width;
        s_invalidation_totals.max_event_height =
            s_invalidation_window.max_event_height;
    }

    const uint64_t union_pixels = lvgl_port_invalidation_union_pixels();
    if (union_pixels > s_invalidation_totals.max_union_pixels) {
        s_invalidation_totals.max_union_pixels = union_pixels;
    }

    if (s_invalidation_window.bounds_valid) {
        const uint32_t width =
            static_cast<uint32_t>(lv_area_get_width(&s_invalidation_window.bounds));
        const uint32_t height =
            static_cast<uint32_t>(lv_area_get_height(&s_invalidation_window.bounds));
        const uint64_t pixels = static_cast<uint64_t>(width) * height;
        if (pixels > s_invalidation_totals.max_bounds_pixels) {
            s_invalidation_totals.max_bounds_pixels = pixels;
            s_invalidation_totals.max_bounds_width = width;
            s_invalidation_totals.max_bounds_height = height;
        }
    }

    memset(&s_invalidation_window, 0, sizeof(s_invalidation_window));
}

static void lvgl_port_invalidation_diag_cb(lv_event_t *event)
{
    if (event == nullptr) return;

    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_INVALIDATE_AREA) {
        const lv_area_t *area =
            static_cast<const lv_area_t *>(lv_event_get_param(event));
        if (area == nullptr) return;

        const uint32_t width = static_cast<uint32_t>(lv_area_get_width(area));
        const uint32_t height = static_cast<uint32_t>(lv_area_get_height(area));
        const uint64_t pixels = lvgl_port_area_pixels(area);

        s_invalidation_window.request_count++;
        s_invalidation_window.requested_pixels += pixels;
        if (pixels > s_invalidation_window.max_event_pixels) {
            s_invalidation_window.max_event_pixels = pixels;
            s_invalidation_window.max_event_width = width;
            s_invalidation_window.max_event_height = height;
        }

        lvgl_port_extend_invalidation_bounds(area);

        /* Mirror LVGL's single-area containment check before queue insertion. */
        for (uint32_t i = 0U; i < s_invalidation_window.stored_count; ++i) {
            const lv_area_t *stored = &s_invalidation_window.stored_areas[i];
            const bool contained =
                area->x1 >= stored->x1 && area->y1 >= stored->y1 &&
                area->x2 <= stored->x2 && area->y2 <= stored->y2;
            if (contained) return;
        }

        s_invalidation_window.distinct_count++;
        s_invalidation_window.noncontained_pixels += pixels;

        if (s_invalidation_window.distinct_count > LVGL_INV_DIAG_CAPACITY) {
            /*
             * This is the exact point where LVGL replaces its 32 queued
             * rectangles with the full screen. Mirror that effective queue
             * state so subsequent requests are correctly treated as contained.
             */
            const lv_display_t *disp = lv_display_get_default();
            const int32_t hor_res =
                disp != nullptr ? lv_display_get_horizontal_resolution(disp) : 0;
            const int32_t ver_res =
                disp != nullptr ? lv_display_get_vertical_resolution(disp) : 0;

            s_invalidation_window.overflowed = true;
            if (hor_res > 0 && ver_res > 0) {
                const lv_area_t full_area = {0, 0, hor_res - 1, ver_res - 1};
                s_invalidation_window.stored_areas[0] = full_area;
                s_invalidation_window.stored_count = 1U;
                lvgl_port_extend_invalidation_bounds(&full_area);
            }
        }
        else if (!s_invalidation_window.overflowed &&
                 s_invalidation_window.stored_count < LVGL_INV_DIAG_CAPACITY) {
            s_invalidation_window.stored_areas[
                s_invalidation_window.stored_count++] = *area;
        }
        return;
    }

    if (code == LV_EVENT_REFR_READY) {
        lvgl_port_finish_invalidation_frame();
    }
}

static void lvgl_port_refresh_diag_cb(lv_event_t *event)
{
    if (event == nullptr) return;

    static bool first_refresh_start_logged;
    static bool first_refresh_ready_logged;

    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_REFR_START && !first_refresh_start_logged) {
        first_refresh_start_logged = true;
        ESP_LOGI(TAG, "First LVGL display refresh started");
    } else if (code == LV_EVENT_REFR_READY && !first_refresh_ready_logged) {
        first_refresh_ready_logged = true;
        ESP_LOGI(TAG, "First LVGL display refresh completed");
    }
}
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

constexpr uint32_t LVGL_PROFILE_MAX_OBJECTS = 64;
constexpr uint32_t LVGL_PROFILE_OBJECT_NAME_LEN = 40;

struct lvgl_profile_object_callsite_t {
    uintptr_t pc;
    uint32_t calls;
};

struct lvgl_profile_object_t {
    const lv_obj_t *object;
    const lv_obj_t *parent;
    char name[LVGL_PROFILE_OBJECT_NAME_LEN];
    char parent_name[LVGL_PROFILE_OBJECT_NAME_LEN];
    int32_t sibling_index;
    uint32_t child_count;
    uint32_t calls;
    uint32_t full_calls;
    uint32_t area_calls;
    uint64_t requested_pixels;
    uint64_t max_area_pixels;
    uint32_t max_area_width;
    uint32_t max_area_height;
    lv_area_t object_coords;
    lv_area_t max_area;
    lvgl_profile_object_callsite_t callsites[3];
    uint32_t untracked_callsite_calls;
};

static portMUX_TYPE s_profile_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_profile_active;
static EXT_RAM_BSS_ATTR lvgl_profile_task_t s_profile_tasks[LVGL_PROFILE_MAX_TASKS];
static EXT_RAM_BSS_ATTR lvgl_profile_aggregate_t s_profile_aggregates[LVGL_PROFILE_MAX_AGGREGATES];
static EXT_RAM_BSS_ATTR lvgl_profile_object_t s_profile_objects[LVGL_PROFILE_MAX_OBJECTS];
static uint32_t s_profile_object_count;
static uint32_t s_profile_object_dropped_calls;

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
static EXT_RAM_BSS_ATTR TaskStatus_t s_runtime_status[LVGL_PROFILE_MAX_RUNTIME_TASKS];
static EXT_RAM_BSS_ATTR lvgl_profile_runtime_start_t s_runtime_start[LVGL_PROFILE_MAX_RUNTIME_TASKS];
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
        ESP_LOGI(TAG, "LVGL task runtime stats unavailable at login start");
        return;
    }

    configRUN_TIME_COUNTER_TYPE end_total = 0;
    const UBaseType_t end_count = uxTaskGetSystemState(
        s_runtime_status, LVGL_PROFILE_MAX_RUNTIME_TASKS, &end_total);
    if (end_count == 0 || end_count > LVGL_PROFILE_MAX_RUNTIME_TASKS) {
        ESP_LOGI(TAG, "LVGL task runtime stats unavailable at login end");
        return;
    }
    const uint64_t elapsed_us =
        static_cast<uint64_t>(
            static_cast<configRUN_TIME_COUNTER_TYPE>(
                end_total - s_runtime_start_total));
    if (elapsed_us == 0U) {
        ESP_LOGI(TAG, "LVGL task runtime stats interval was zero");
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

static void lvgl_profile_copy_object_name(char *dest, const char *src)
{
    uint32_t i = 0U;
    if (src != nullptr) {
        while (i + 1U < LVGL_PROFILE_OBJECT_NAME_LEN && src[i] != '\0') {
            dest[i] = src[i];
            ++i;
        }
    }
    dest[i] = '\0';
}

static void lvgl_profile_record_object_invalidation(const lv_obj_t *obj,
                                                    const lv_area_t *requested_area,
                                                    bool full_object,
                                                    uintptr_t caller_pc)
{
    if (!s_profile_active || obj == nullptr) return;

    lv_area_t visible_area = {};
    if (requested_area != nullptr) {
        visible_area = *requested_area;
    }
    else {
        lv_obj_get_coords(obj, &visible_area);
    }

    /* Use LVGL's own visibility clipping to avoid counting fully clipped objects. */
    if (!lv_obj_area_is_visible(obj, &visible_area)) return;

    const uint64_t pixels = lvgl_port_area_pixels(&visible_area);
    if (pixels == 0U) return;

    char object_name[LVGL_PROFILE_OBJECT_NAME_LEN] = {};
    char parent_name[LVGL_PROFILE_OBJECT_NAME_LEN] = {};

    const lv_obj_class_t *obj_class = lv_obj_get_class(obj);
    lvgl_profile_copy_object_name(
        object_name, obj_class != nullptr ? obj_class->name : "<unknown>");
#if LV_USE_OBJ_NAME
    lv_obj_get_name_resolved(obj, object_name, sizeof(object_name));
#endif

    const lv_obj_t *parent = lv_obj_get_parent(obj);
    if (parent != nullptr) {
        const lv_obj_class_t *parent_class = lv_obj_get_class(parent);
        lvgl_profile_copy_object_name(
            parent_name, parent_class != nullptr ? parent_class->name : "<unknown>");
#if LV_USE_OBJ_NAME
        lv_obj_get_name_resolved(parent, parent_name, sizeof(parent_name));
#endif
    }
    else {
        lvgl_profile_copy_object_name(parent_name, "<screen>");
    }

    lv_area_t object_coords = {};
    lv_obj_get_coords(obj, &object_coords);
    const int32_t sibling_index = lv_obj_get_index(obj);
    const uint32_t child_count = lv_obj_get_child_count(obj);

    portENTER_CRITICAL(&s_profile_mux);
    if (s_profile_active) {
        lvgl_profile_object_t *entry = nullptr;
        lvgl_profile_object_t *available = nullptr;

        for (uint32_t i = 0U; i < LVGL_PROFILE_MAX_OBJECTS; ++i) {
            lvgl_profile_object_t *candidate = &s_profile_objects[i];
            if (candidate->object == obj) {
                entry = candidate;
                break;
            }
            if (available == nullptr && candidate->object == nullptr) {
                available = candidate;
            }
        }

        if (entry == nullptr) {
            entry = available;
            if (entry != nullptr) {
                memset(entry, 0, sizeof(*entry));
                entry->object = obj;
                entry->parent = parent;
                entry->sibling_index = sibling_index;
                entry->child_count = child_count;
                entry->object_coords = object_coords;
                lvgl_profile_copy_object_name(entry->name, object_name);
                lvgl_profile_copy_object_name(entry->parent_name, parent_name);
                s_profile_object_count++;
            }
        }

        if (entry != nullptr) {
            entry->calls++;
            if (full_object) entry->full_calls++;
            else entry->area_calls++;
            entry->requested_pixels += pixels;
            if (pixels > entry->max_area_pixels) {
                entry->max_area_pixels = pixels;
                entry->max_area_width =
                    static_cast<uint32_t>(lv_area_get_width(&visible_area));
                entry->max_area_height =
                    static_cast<uint32_t>(lv_area_get_height(&visible_area));
                entry->max_area = visible_area;
            }

            bool callsite_found = false;
            uint32_t empty_callsite = 3U;
            for (uint32_t i = 0U; i < 3U; ++i) {
                if (entry->callsites[i].pc == caller_pc) {
                    entry->callsites[i].calls++;
                    callsite_found = true;
                    break;
                }
                if (empty_callsite == 3U && entry->callsites[i].calls == 0U) {
                    empty_callsite = i;
                }
            }
            if (!callsite_found) {
                if (empty_callsite < 3U) {
                    entry->callsites[empty_callsite].pc = caller_pc;
                    entry->callsites[empty_callsite].calls = 1U;
                }
                else {
                    entry->untracked_callsite_calls++;
                }
            }
        }
        else {
            s_profile_object_dropped_calls++;
        }
    }
    portEXIT_CRITICAL(&s_profile_mux);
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

#if CONFIG_LV_USE_PROFILER
/*
 * Linker-wrapped LVGL invalidation entry points preserve the originating
 * lv_obj_t before LVGL reduces it to a display-level rectangle event.
 */
extern "C" lv_result_t __real_lv_obj_invalidate(const lv_obj_t *obj);
extern "C" lv_result_t __real_lv_obj_invalidate_area(const lv_obj_t *obj,
                                                       const lv_area_t *area);

extern "C" lv_result_t __wrap_lv_obj_invalidate(const lv_obj_t *obj)
{
    lvgl_profile_record_object_invalidation(
        obj, nullptr, true,
        reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    return __real_lv_obj_invalidate(obj);
}

extern "C" lv_result_t __wrap_lv_obj_invalidate_area(const lv_obj_t *obj,
                                                       const lv_area_t *area)
{
    lvgl_profile_record_object_invalidation(
        obj, area, false,
        reinterpret_cast<uintptr_t>(__builtin_return_address(0)));
    return __real_lv_obj_invalidate_area(obj, area);
}
#endif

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
    memset(s_profile_objects, 0, sizeof(s_profile_objects));
    s_profile_object_count = 0U;
    s_profile_object_dropped_calls = 0U;
    s_profile_active = false;
    portEXIT_CRITICAL(&s_profile_mux);

    memset(&s_invalidation_window, 0, sizeof(s_invalidation_window));
    memset(&s_invalidation_totals, 0, sizeof(s_invalidation_totals));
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

    ESP_LOGI(TAG,
             "LVGL invalidation profile: refreshes=%llu requests=%llu distinct=%llu "
             "max_requests=%lu max_distinct=%lu overflow_frames=%llu "
             "max_event=%lux%lu/%llu px max_union=%llu px "
             "max_bounds=%lux%lu/%llu px requested_pixels=%llu noncontained_pixels=%llu",
             (unsigned long long)s_invalidation_totals.refresh_count,
             (unsigned long long)s_invalidation_totals.request_count,
             (unsigned long long)s_invalidation_totals.distinct_count,
             (unsigned long)s_invalidation_totals.max_requests_per_refresh,
             (unsigned long)s_invalidation_totals.max_distinct_per_refresh,
             (unsigned long long)s_invalidation_totals.overflow_frames,
             (unsigned long)s_invalidation_totals.max_event_width,
             (unsigned long)s_invalidation_totals.max_event_height,
             (unsigned long long)s_invalidation_totals.max_event_pixels,
             (unsigned long long)s_invalidation_totals.max_union_pixels,
             (unsigned long)s_invalidation_totals.max_bounds_width,
             (unsigned long)s_invalidation_totals.max_bounds_height,
             (unsigned long long)s_invalidation_totals.max_bounds_pixels,
             (unsigned long long)s_invalidation_totals.requested_pixels,
             (unsigned long long)s_invalidation_totals.noncontained_pixels);

    ESP_LOGI(TAG,
             "LVGL invalidate sources: tracked_objects=%lu dropped_calls=%lu",
             (unsigned long)s_profile_object_count,
             (unsigned long)s_profile_object_dropped_calls);

    bool object_reported[LVGL_PROFILE_MAX_OBJECTS] = {};
    for (uint32_t rank = 0U; rank < 12U; ++rank) {
        uint32_t best_index = LVGL_PROFILE_MAX_OBJECTS;
        uint64_t best_pixels = 0U;

        for (uint32_t i = 0U; i < LVGL_PROFILE_MAX_OBJECTS; ++i) {
            const lvgl_profile_object_t *candidate = &s_profile_objects[i];
            if (object_reported[i] || candidate->object == nullptr) continue;
            if (candidate->requested_pixels > best_pixels) {
                best_pixels = candidate->requested_pixels;
                best_index = i;
            }
        }

        if (best_index == LVGL_PROFILE_MAX_OBJECTS) break;
        object_reported[best_index] = true;

        const lvgl_profile_object_t *object = &s_profile_objects[best_index];
        ESP_LOGI(TAG,
                 "LVGL invalidate source: rank=%lu object=%s ptr=%p "
                 "parent=%s/%p index=%ld children=%lu calls=%lu "
                 "full=%lu partial=%lu requested=%llu px "
                 "object_rect=%ld,%ld-%ld,%ld max_area=%lux%lu/%llu px "
                 "rect=%ld,%ld-%ld,%ld sites=%p:%lu,%p:%lu,%p:%lu "
                 "other_site_calls=%lu",
                 (unsigned long)(rank + 1U),
                 object->name, (const void *)object->object,
                 object->parent_name, (const void *)object->parent,
                 (long)object->sibling_index, (unsigned long)object->child_count,
                 (unsigned long)object->calls,
                 (unsigned long)object->full_calls,
                 (unsigned long)object->area_calls,
                 (unsigned long long)object->requested_pixels,
                 (long)object->object_coords.x1, (long)object->object_coords.y1,
                 (long)object->object_coords.x2, (long)object->object_coords.y2,
                 (unsigned long)object->max_area_width,
                 (unsigned long)object->max_area_height,
                 (unsigned long long)object->max_area_pixels,
                 (long)object->max_area.x1, (long)object->max_area.y1,
                 (long)object->max_area.x2, (long)object->max_area.y2,
                 (void *)object->callsites[0].pc,
                 (unsigned long)object->callsites[0].calls,
                 (void *)object->callsites[1].pc,
                 (unsigned long)object->callsites[1].calls,
                 (void *)object->callsites[2].pc,
                 (unsigned long)object->callsites[2].calls,
                 (unsigned long)object->untracked_callsite_calls);
    }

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
    ESP_LOGI(TAG, "LVGL profiler unavailable: CONFIG_LV_USE_PROFILER is disabled");
#endif
}

#if SIBOS_CFG_DISPLAY_PORT_COLOR_CALIBRATION_ENABLE && \
    ((SIBOS_CFG_DISPLAY_PORT_COLOR_RED_GAIN != 100) || \
     (SIBOS_CFG_DISPLAY_PORT_COLOR_GREEN_GAIN != 100) || \
     (SIBOS_CFG_DISPLAY_PORT_COLOR_BLUE_GAIN != 100))
#define DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE 1
#else
#define DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE 0
#endif

namespace {

constexpr uint32_t COLOR_CALIBRATION_CHUNK_PIXELS = 2048;

#if SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH

// LVGL's RGB888 pixels are stored B,G,R. Repack them explicitly into the
// ILI9341's RGB666 wire order: R,G,B, with the unused low two bits cleared.
// This deliberately bypasses LovyanGFX's automatic RGB888 source conversion
// so the controller receives an unambiguous three-byte pixel stream.
/*
 * Use two DMA-capable staging chunks. While SPI2 transmits one chunk,
 * Core 1 can prepare the next one without modifying memory still owned by DMA.
 */
alignas(4) static uint8_t s_rgb666_chunk[2][COLOR_CALIBRATION_CHUNK_PIXELS * 3];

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
    build_channel_lut(s_red_lut, 255U, SIBOS_CFG_DISPLAY_PORT_COLOR_RED_GAIN);
    build_channel_lut(s_green_lut, 255U, SIBOS_CFG_DISPLAY_PORT_COLOR_GREEN_GAIN);
    build_channel_lut(s_blue_lut, 255U, SIBOS_CFG_DISPLAY_PORT_COLOR_BLUE_GAIN);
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
    build_channel_lut(s_red_lut, 31U, SIBOS_CFG_DISPLAY_PORT_COLOR_RED_GAIN);
    build_channel_lut(s_green_lut, 63U, SIBOS_CFG_DISPLAY_PORT_COLOR_GREEN_GAIN);
    build_channel_lut(s_blue_lut, 31U, SIBOS_CFG_DISPLAY_PORT_COLOR_BLUE_GAIN);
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

#endif // SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH

} // namespace

// FPS cap for legacy mode (~13 FPS = ~77ms per frame)
#if CONFIG_DISPLAY_PORT_LEGACY_FPS_CAP
static uint32_t s_last_flush_time = 0;
static const uint32_t LEGACY_MIN_FLUSH_INTERVAL_MS = 77;  // ~13 FPS
#endif

static bool s_first_flush_logged;
#if SIBOS_CFG_DISPLAY_COLOR_READBACK_DIAG_ENABLE && !SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
static bool s_theme_color_readback_done;
struct theme_color_diag_sample_t {
    uint16_t expected_rgb565;
    const char *name;
    bool done;
};
static theme_color_diag_sample_t s_theme_color_diag_samples[] = {
    {0xFFFF, "panel #FFFFFF", false},
    {0xD6FD, "border #D5DEE8", false},
    {0xDF3D, "grid #DEE6EF", false},
    {0x7412, "muted #718096", false},
    {0xFFDF, "knob #F8FAFC", false},
};
#endif

#if SIBOS_CFG_DISPLAY_COLOR_READBACK_DIAG_ENABLE && SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
struct theme_color_diag_rgb888_t {
    uint32_t expected_rgb888;
    const char *name;
    bool done;
};
static theme_color_diag_rgb888_t s_theme_color_diag_rgb888_samples[] = {
    {0xF8FAFC, "background #F8FAFC", false},
    {0xFFFFFF, "panel #FFFFFF", false},
    {0xD5DEE8, "border #D5DEE8", false},
    {0xDEE6EF, "grid #DEE6EF", false},
    {0x718096, "muted #718096", false},
    {0xF8FAFC, "knob #F8FAFC", false},
};
#endif

// Flush callback: transfer the LVGL draw buffer through LovyanGFX.
static void my_disp_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    if (s_display_power_save) {
        /* Keep LVGL's refresh pipeline moving while the controller sleeps. */
        lv_display_flush_ready(disp);
        return;
    }

    const uint32_t w = static_cast<uint32_t>(area->x2 - area->x1 + 1);
    const uint32_t h = static_cast<uint32_t>(area->y2 - area->y1 + 1);
    const uint32_t pixel_count = w * h;
#if SIBOS_CFG_DISPLAY_COLOR_READBACK_DIAG_ENABLE && SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    constexpr size_t N = sizeof(s_theme_color_diag_rgb888_samples) / sizeof(s_theme_color_diag_rgb888_samples[0]);
    bool hit[N] = {}; int16_t sx[N] = {}, sy[N] = {}; uint8_t bgr[N][3] = {};
    for (uint32_t i = 0; i < pixel_count; ++i) {
        const uint8_t *p = px_map + i * 3U;
        const uint32_t c = (uint32_t(p[2]) << 16) | (uint32_t(p[1]) << 8) | p[0];
        for (size_t j = 0; j < N; ++j) if (!s_theme_color_diag_rgb888_samples[j].done && !hit[j] && c == s_theme_color_diag_rgb888_samples[j].expected_rgb888) { hit[j] = true; sx[j] = area->x1 + i % w; sy[j] = area->y1 + i / w; bgr[j][0] = p[0]; bgr[j][1] = p[1]; bgr[j][2] = p[2]; }
    }
#endif
#if SIBOS_CFG_DISPLAY_COLOR_READBACK_DIAG_ENABLE && !SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    /* Sample the opaque page background, away from dashboard cards/overlays. */
    constexpr int32_t COLOR_DIAG_X = 310;
    constexpr int32_t COLOR_DIAG_Y = 230;
    bool readback_this_flush = false;
    uint16_t color_diag_lvgl_rgb565 = 0U;
    uint16_t color_diag_panel_set_rgb565 = 0U;
    constexpr size_t THEME_SAMPLE_COUNT =
        sizeof(s_theme_color_diag_samples) / sizeof(s_theme_color_diag_samples[0]);
    bool theme_sample_this_flush[THEME_SAMPLE_COUNT] = {};
    int16_t theme_sample_x[THEME_SAMPLE_COUNT] = {};
    int16_t theme_sample_y[THEME_SAMPLE_COUNT] = {};
    uint16_t theme_sample_input_swapped[THEME_SAMPLE_COUNT] = {};
    const uint16_t *theme_pixels = reinterpret_cast<const uint16_t *>(px_map);
    for (uint32_t i = 0; i < pixel_count; ++i) {
        const uint16_t native = lv_color_swap_16(theme_pixels[i]);
        for (size_t sample = 0; sample < THEME_SAMPLE_COUNT; ++sample) {
            if (!s_theme_color_diag_samples[sample].done &&
                !theme_sample_this_flush[sample] &&
                native == s_theme_color_diag_samples[sample].expected_rgb565) {
                theme_sample_this_flush[sample] = true;
                theme_sample_x[sample] = static_cast<int16_t>(area->x1 + (i % w));
                theme_sample_y[sample] = static_cast<int16_t>(area->y1 + (i / w));
                theme_sample_input_swapped[sample] = theme_pixels[i];
            }
        }
    }
    if (!s_theme_color_readback_done && area->x1 <= COLOR_DIAG_X && area->x2 >= COLOR_DIAG_X && area->y1 <= COLOR_DIAG_Y && area->y2 >= COLOR_DIAG_Y) {
        const uint32_t sample_index = static_cast<uint32_t>(COLOR_DIAG_Y - area->y1) * w + static_cast<uint32_t>(COLOR_DIAG_X - area->x1);
        const uint16_t *source = reinterpret_cast<const uint16_t *>(px_map);
        const uint16_t input_swapped = source[sample_index];
        uint16_t output_swapped = input_swapped;
#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
        output_swapped = calibrate_rgb565_swapped(input_swapped);
#endif
        color_diag_lvgl_rgb565 = lv_color_swap_16(input_swapped);
        color_diag_panel_set_rgb565 = lv_color_swap_16(output_swapped);
        readback_this_flush = true;
    }
#endif
    const int64_t flush_started_us = esp_timer_get_time();

    if (!s_first_flush_logged) {
        s_first_flush_logged = true;
        ESP_LOGI(TAG,
                 "First LVGL flush reached LovyanGFX: area=(%d,%d %ux%u), pixels=%lu",
                 (int)area->x1, (int)area->y1,
                 (unsigned)w, (unsigned)h,
                 (unsigned long)pixel_count);
    }
    int64_t convert_elapsed_us = 0;
    int64_t write_elapsed_us = 0;

    lcd.startWrite();
    lcd.setAddrWindow(area->x1, area->y1, w, h);
#if SIBOS_CFG_LVGL_DIAG_DISPLAY_IO
    const int64_t setup_elapsed_us = esp_timer_get_time() - flush_started_us;
#endif

#if SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH

    const uint8_t *source = px_map;

    // Convert in bounded chunks so full-frame flushes never need a second
    // full-screen framebuffer. The temporary bytes already match the panel
    // transfer format, so swap=false requests a direct three-byte copy.
    uint32_t chunk_index = 0U;
    for (uint32_t offset = 0; offset < pixel_count; ++chunk_index) {
        uint32_t chunk_count = pixel_count - offset;
        if (chunk_count > COLOR_CALIBRATION_CHUNK_PIXELS) {
            chunk_count = COLOR_CALIBRATION_CHUNK_PIXELS;
        }

        uint8_t *chunk = s_rgb666_chunk[chunk_index & 1U];
        const int64_t convert_started_us = esp_timer_get_time();
        for (uint32_t i = 0; i < chunk_count; ++i) {
            convert_rgb888_bgr_to_ili9341_rgb666(
                source + ((offset + i) * 3U),
                chunk + (i * 3U));
        }
        convert_elapsed_us += esp_timer_get_time() - convert_started_us;

        /*
         * The DMA write can continue after this call returns. The other
         * staging chunk is filled next; LovyanGFX waits for the previous SPI
         * transaction before starting the next DMA write. endWrite() waits
         * for the final transfer before this flush callback returns.
         */
        const int64_t write_started_us = esp_timer_get_time();
        lcd.writePixelsDMA(static_cast<const void *>(chunk),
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

#endif // SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH

    const int64_t end_write_started_us = esp_timer_get_time();
    lcd.endWrite();
#if SIBOS_CFG_DISPLAY_COLOR_READBACK_DIAG_ENABLE && SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    for (size_t j = 0; j < N; ++j) if (hit[j]) {
        const auto q = lcd.readPixelRGB(sx[j], sy[j]);
        ESP_LOGI(TAG, "THEME RGB666 %s @(%d,%d): LVGL=(%u,%u,%u) sent=(%u,%u,%u) panel=(%u,%u,%u)", s_theme_color_diag_rgb888_samples[j].name, sx[j], sy[j], static_cast<unsigned>(bgr[j][2]), static_cast<unsigned>(bgr[j][1]), static_cast<unsigned>(bgr[j][0]), static_cast<unsigned>(bgr[j][2] & 0xFCU), static_cast<unsigned>(bgr[j][1] & 0xFCU), static_cast<unsigned>(bgr[j][0] & 0xFCU), static_cast<unsigned>(q.r), static_cast<unsigned>(q.g), static_cast<unsigned>(q.b));
        s_theme_color_diag_rgb888_samples[j].done = true;
    }
#endif
#if SIBOS_CFG_DISPLAY_COLOR_READBACK_DIAG_ENABLE && !SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    for (size_t sample = 0; sample < THEME_SAMPLE_COUNT; ++sample) {
        if (!theme_sample_this_flush[sample]) continue;
        uint16_t output_swapped = theme_sample_input_swapped[sample];
#if DISPLAY_PORT_COLOR_CALIBRATION_ACTIVE
        output_swapped = calibrate_rgb565_swapped(output_swapped);
#endif
        const uint16_t panel_set_rgb565 = lv_color_swap_16(output_swapped);
        const uint16_t panel_get_rgb565 = lcd.readPixel(theme_sample_x[sample], theme_sample_y[sample]);
        const auto panel_get_rgb888 = lcd.readPixelRGB(theme_sample_x[sample], theme_sample_y[sample]);
        ESP_LOGI(TAG,
                 "THEME GRAY READBACK %s @(%d,%d): LVGL=%04X sent=%04X panel=%04X RGB888=(%u,%u,%u)",
                 s_theme_color_diag_samples[sample].name,
                 theme_sample_x[sample], theme_sample_y[sample],
                 lv_color_swap_16(theme_sample_input_swapped[sample]),
                 panel_set_rgb565, panel_get_rgb565,
                 static_cast<unsigned>(panel_get_rgb888.r),
                 static_cast<unsigned>(panel_get_rgb888.g),
                 static_cast<unsigned>(panel_get_rgb888.b));
        s_theme_color_diag_samples[sample].done = true;
    }
    if (readback_this_flush) {
        const uint16_t panel_get_rgb565 = lcd.readPixel(COLOR_DIAG_X, COLOR_DIAG_Y);
        const auto panel_get_rgb888 = lcd.readPixelRGB(COLOR_DIAG_X, COLOR_DIAG_Y);
        ESP_LOGI(TAG, "COLOR READBACK @(%d,%d): LVGL-buffer RGB565=%04X, panel-set RGB565=%04X, panel-get RGB565=%04X", COLOR_DIAG_X, COLOR_DIAG_Y, color_diag_lvgl_rgb565, color_diag_panel_set_rgb565, panel_get_rgb565);
        ESP_LOGI(TAG, "COLOR READBACK RGB888: panel-get=(R:%u G:%u B:%u)", static_cast<unsigned>(panel_get_rgb888.r), static_cast<unsigned>(panel_get_rgb888.g), static_cast<unsigned>(panel_get_rgb888.b));
        s_theme_color_readback_done = true;
    }
#endif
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

#if SIBOS_CFG_LVGL_DIAG_DISPLAY_IO
    if (flush_elapsed_us >= 20000) {
        ESP_LOGI(TAG,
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
#endif /* SIBOS_CFG_LVGL_DIAG_DISPLAY_IO */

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
    static bool first_touch_entry_logged;
    static bool first_touch_return_logged;

    if (!s_touch_enabled.load(std::memory_order_relaxed)) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    uint_fast16_t touchX = 0, touchY = 0;
    const int64_t touch_started_us = esp_timer_get_time();
    if (!first_touch_entry_logged) {
        first_touch_entry_logged = true;
        ESP_LOGI(TAG, "First LVGL touch read entered; calling LovyanGFX lcd.getTouch()");
    }
    bool touched = lcd.getTouch(&touchX, &touchY);
    const int64_t touch_elapsed_us =
        esp_timer_get_time() - touch_started_us;
    if (!first_touch_return_logged) {
        first_touch_return_logged = true;
        ESP_LOGI(TAG,
                 "First LVGL touch read returned after %lld us (touched=%s)",
                 (long long)touch_elapsed_us,
                 touched ? "yes" : "no");
    }

    s_perf_stats.touch_read_count++;
    s_perf_stats.touch_total_us += (uint64_t)touch_elapsed_us;
    if ((uint64_t)touch_elapsed_us > s_perf_stats.touch_max_us) {
        s_perf_stats.touch_max_us = (uint64_t)touch_elapsed_us;
    }

    if (SIBOS_CFG_LVGL_DIAG_DISPLAY_IO && touch_elapsed_us >= 20000) {
        ESP_LOGI(TAG, "Slow XPT2046 touch read: %lld us",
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
    lv_display_add_event_cb(disp, lvgl_port_invalidation_diag_cb,
                            LV_EVENT_INVALIDATE_AREA, nullptr);
    lv_display_add_event_cb(disp, lvgl_port_invalidation_diag_cb,
                            LV_EVENT_REFR_READY, nullptr);
    lv_display_add_event_cb(disp, lvgl_port_refresh_diag_cb,
                            LV_EVENT_REFR_START, nullptr);
    lv_display_add_event_cb(disp, lvgl_port_refresh_diag_cb,
                            LV_EVENT_REFR_READY, nullptr);
}

void lvgl_port_set_touch_enabled(bool enabled)
{
    s_touch_enabled.store(enabled, std::memory_order_relaxed);
    ESP_LOGI(TAG, "LVGL pointer input %s", enabled ? "enabled" : "suppressed");
}

void lvgl_port_show_boot_splash(const char *firmware_version)
{
    const int32_t width = lcd.width();
    const int32_t height = lcd.height();
    if (width < 160 || height < 120) {
        ESP_LOGW(TAG, "Skipping boot splash: invalid panel size %ldx%ld",
                 static_cast<long>(width), static_cast<long>(height));
        return;
    }

    const int32_t center_x = width / 2;
    const int32_t content_shift_y = height / 30;  // 8 px on the 320x240 panel.
    const int32_t logo_center_y = height * 23 / 100 - content_shift_y;
    const int32_t title_y = height * 46 / 100 - content_shift_y;
    const int32_t subtitle_y = height * 58 / 100 - content_shift_y;
    const int32_t divider_y = height * 68 / 100 - content_shift_y;
    const int32_t status_y = height * 77 / 100 - content_shift_y;
    const int32_t progress_y = height * 86 / 100 - content_shift_y;
    const int32_t version_y = height * 94 / 100 - content_shift_y;

    const uint32_t background = lcd.color888(18, 31, 46);
    const uint32_t panel_line = lcd.color888(47, 67, 87);
    const uint32_t logo_fill = lcd.color888(27, 49, 69);
    const uint32_t accent = lcd.color888(83, 190, 222);
    const uint32_t foreground = lcd.color888(241, 246, 250);
    const uint32_t secondary = lcd.color888(157, 179, 197);
    const uint32_t progress_track = lcd.color888(48, 69, 88);

    char version_text[48];
    if (firmware_version != nullptr && firmware_version[0] != '\0') {
        snprintf(version_text, sizeof(version_text), "FIRMWARE  %s",
                 firmware_version);
    } else {
        snprintf(version_text, sizeof(version_text), "FIRMWARE BUILD");
    }
    version_text[sizeof(version_text) - 1U] = '\0';

    lcd.startWrite();
    lcd.fillScreen(background);

    /* A restrained frame gives the splash a deliberate, finished boundary. */
    lcd.drawRoundRect(8, 8, width - 16, height - 16, 10, panel_line);

    /* Use a real S glyph so the mark cannot be mistaken for a Z. */
    const int32_t logo_size = 42;
    const int32_t logo_left = center_x - logo_size / 2;
    const int32_t logo_top = logo_center_y - logo_size / 2;
    lcd.fillRoundRect(logo_left, logo_top, logo_size, logo_size, 9, logo_fill);
    lcd.drawRoundRect(logo_left, logo_top, logo_size, logo_size, 9, accent);

    lcd.setTextDatum(lgfx::middle_center);
    lcd.setFont(&fonts::Font4);
    lcd.setTextColor(accent, logo_fill);
    lcd.drawString("S", center_x, logo_center_y);

    lcd.setTextDatum(lgfx::middle_center);
    lcd.setFont(&fonts::Font4);
    lcd.setTextColor(foreground, background);
    lcd.drawString("SIBOS", center_x, title_y);

    lcd.setFont(&fonts::Font2);
    lcd.setTextColor(secondary, background);
    lcd.drawString("ESP32-S3 CONTROL SYSTEM", center_x, subtitle_y);

    lcd.drawFastHLine(width / 4, divider_y, width / 2, panel_line);

    lcd.setFont(&fonts::Font2);
    lcd.setTextColor(foreground, background);
    lcd.drawString("INITIALIZING SYSTEM", center_x, status_y);

    const int32_t progress_width = width / 2;
    const int32_t progress_height = 4;
    const int32_t progress_x = center_x - progress_width / 2;
    lcd.fillRoundRect(progress_x, progress_y, progress_width,
                      progress_height, 2, progress_track);
    lcd.fillRoundRect(progress_x, progress_y, progress_width / 3,
                      progress_height, 2, accent);

    lcd.setFont(&fonts::Font0);
    lcd.setTextColor(secondary, background);
    lcd.drawString(version_text, center_x, version_y);

    lcd.endWrite();
    ESP_LOGI(TAG, "Native LovyanGFX boot splash rendered (%ldx%ld)",
             static_cast<long>(width), static_cast<long>(height));
}

void lvgl_port_set_power_save(bool enabled)
{
    if (s_display_power_save == enabled) {
        return;
    }

    if (enabled) {
        /* Stop panel updates, then cut backlight power through BOARD_LCD_BL. */
        s_display_power_save = true;
        const esp_err_t backlight_error = lcd_backlight_set(false);
        if (backlight_error != ESP_OK) {
            ESP_LOGW(TAG, "Could not switch LCD backlight OFF: %s",
                     esp_err_to_name(backlight_error));
        }
        lcd.sleep();
        ESP_LOGI(TAG, "ILI9341 entered display sleep (backlight OFF)");
    } else {
        /* Bring the controller out of sleep before restoring its backlight. */
        lcd.wakeup();
        s_display_power_save = false;
        const esp_err_t backlight_error = lcd_backlight_set(true);
        if (backlight_error != ESP_OK) {
            ESP_LOGW(TAG, "Could not switch LCD backlight ON: %s",
                     esp_err_to_name(backlight_error));
        }
        ESP_LOGI(TAG, "ILI9341 left display sleep (backlight ON)");
    }
}

void lcd_init(void)
{
    /* Keep the backlight off while the controller is being initialized. */
    const esp_err_t backlight_init_error = lcd_backlight_gpio_init();
    if (backlight_init_error != ESP_OK) {
        ESP_LOGE(TAG, "Could not initialize LCD backlight GPIO%u: %s",
                 static_cast<unsigned>(BOARD_LCD_BL),
                 esp_err_to_name(backlight_init_error));
    }

    lcd.init();

#if SIBOS_CFG_DISPLAY_ILI9341_GAMMA_PROFILE == SIBOS_DISPLAY_ILI9341_GAMMA_PROFILE_A
    ESP_LOGI(TAG, "ILI9341 gamma profile: A (original LovyanGFX baseline)");
#elif SIBOS_CFG_DISPLAY_ILI9341_GAMMA_PROFILE == SIBOS_DISPLAY_ILI9341_GAMMA_PROFILE_B
    ESP_LOGI(TAG, "ILI9341 gamma profile: B (alternative TFT_eSPI)");
#elif SIBOS_CFG_DISPLAY_ILI9341_GAMMA_PROFILE == SIBOS_DISPLAY_ILI9341_GAMMA_PROFILE_C
    ESP_LOGI(TAG, "ILI9341 gamma profile: C (experimental A-derived curve)");
#else
#error Invalid ILI9341 gamma profile selection
#endif

#if SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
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
#if SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    ESP_LOGI(TAG, "RGB888 -> ILI9341 RGB666 calibration enabled (R=%d%%, G=%d%%, B=%d%%)",
             SIBOS_CFG_DISPLAY_PORT_COLOR_RED_GAIN,
             SIBOS_CFG_DISPLAY_PORT_COLOR_GREEN_GAIN,
             SIBOS_CFG_DISPLAY_PORT_COLOR_BLUE_GAIN);
#else
    ESP_LOGI(TAG, "RGB565 calibration enabled (R=%d%%, G=%d%%, B=%d%%)",
             SIBOS_CFG_DISPLAY_PORT_COLOR_RED_GAIN,
             SIBOS_CFG_DISPLAY_PORT_COLOR_GREEN_GAIN,
             SIBOS_CFG_DISPLAY_PORT_COLOR_BLUE_GAIN);
#endif
#elif SIBOS_CFG_DISPLAY_PORT_COLOR_CALIBRATION_ENABLE
    ESP_LOGI(TAG, "Color calibration enabled with identity gains; pixel path remains unmodified");
#endif

#if SIBOS_CFG_DISPLAY_PORT_COLOR_FORMAT_HIGH
    ESP_LOGI(TAG, "ILI9341 pixel output: RGB666 (3 bytes/pixel), direct RGB byte order");
#endif

    const esp_err_t backlight_error = lcd_backlight_set(true);
    if (backlight_error != ESP_OK) {
        ESP_LOGW(TAG, "Could not switch LCD backlight ON after initialization: %s",
                 esp_err_to_name(backlight_error));
    } else {
        ESP_LOGI(TAG, "LCD backlight enabled on GPIO%u (active-high)",
                 static_cast<unsigned>(BOARD_LCD_BL));
    }
}

lv_indev_t *lvgl_port_register_touchpad(void)
{
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, my_touchpad_read);
    return indev;
}
