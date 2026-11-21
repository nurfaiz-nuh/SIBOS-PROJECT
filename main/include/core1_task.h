#ifndef CORE1_TASK_H
#define CORE1_TASK_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Core 1 task.
 *
 * Owns LVGL: initializes the selected display backend, creates the UI and
 * runs the LVGL timer handler loop.
 *
 * @param arg Unused task argument.
 */
void core1_task(void *arg);

#ifdef __cplusplus
}
#endif

#endif /* CORE1_TASK_H */
