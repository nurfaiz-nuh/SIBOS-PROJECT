#ifndef CORE0_TASK_H
#define CORE0_TASK_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Core 0 task.
 *
 * Reserved for application work that must not run on the LVGL core
 * (for example Wi-Fi handling).
 *
 * @param arg Unused task argument.
 */
void core0_task(void *arg);

#ifdef __cplusplus
}
#endif

#endif /* CORE0_TASK_H */
