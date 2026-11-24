#ifndef TOUCH_TEST_H
#define TOUCH_TEST_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lvgl.h"

/**
 * @brief Create UI for touchscreen test.
 *        Show coords on top-left cornet and marker.
 */
void touch_test_ui_create(void);

#ifdef __cplusplus
}
#endif

#endif /* TOUCH_TEST_H */
