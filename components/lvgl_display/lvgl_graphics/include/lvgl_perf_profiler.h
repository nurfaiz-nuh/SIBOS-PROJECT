#ifndef LVGL_PERF_PROFILER_H
#define LVGL_PERF_PROFILER_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Lightweight project-local LVGL profiler backend.
 * The implementation stores selected begin/end scopes in fixed-size RAM
 * tables; it does not print from the drawing worker.
 */
void lvgl_port_profile_scope_begin(const char *tag);
void lvgl_port_profile_scope_end(const char *tag);

#ifdef __cplusplus
}
#endif

#define LV_PROFILER_BEGIN_TAG(tag) lvgl_port_profile_scope_begin(tag)
#define LV_PROFILER_END_TAG(tag)   lvgl_port_profile_scope_end(tag)
#define LV_PROFILER_BEGIN          LV_PROFILER_BEGIN_TAG(__func__)
#define LV_PROFILER_END            LV_PROFILER_END_TAG(__func__)

#endif /* LVGL_PERF_PROFILER_H */
