#ifndef LVGL_UI_NAVIGATION_SIDEBAR_H
#define LVGL_UI_NAVIGATION_SIDEBAR_H

#include "lvgl.h"
#include "lvgl_ui_types.h"
#include "project_config.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*navigation_sidebar_select_cb_t)(lvgl_master_page_t page, void *user_data);

typedef struct navigation_sidebar navigation_sidebar_t;

typedef struct {
    navigation_sidebar_t *owner;
    lvgl_master_page_t page;
    lv_obj_t *button;
    lv_obj_t *icon_label;
    lv_obj_t *text_label;
    lv_obj_t *custom_icon;
} navigation_sidebar_item_t;

struct navigation_sidebar {
    lv_obj_t *root;
    lv_obj_t *toggle_button;
    lv_obj_t *toggle_icon;
    lv_obj_t *items_container;
    navigation_sidebar_item_t items[LVGL_MASTER_PAGE_COUNT];
    navigation_sidebar_select_cb_t select_cb;
    void *user_data;
    bool expanded;
    lvgl_master_page_t active_page;
    bool active_page_valid;
#if SIBOS_CFG_LVGL_UI_ICON_GLYPH_TEST_MODE
    lv_timer_t *icon_test_timer;
    uint32_t icon_test_step;
#endif
};

void navigation_sidebar_create(navigation_sidebar_t *sidebar,
                               lv_obj_t *parent,
                               int32_t top,
                               int32_t height,
                               navigation_sidebar_select_cb_t select_cb,
                               void *user_data);
void navigation_sidebar_set_active(navigation_sidebar_t *sidebar, lvgl_master_page_t page);
void navigation_sidebar_set_battery(navigation_sidebar_t *sidebar,
                                     lvgl_battery_id_t battery,
                                     bool valid,
                                     float state_of_charge_percent);
void navigation_sidebar_set_mcu_battery(navigation_sidebar_t *sidebar,
                                         bool valid,
                                         float state_of_charge_percent);
void navigation_sidebar_set_weather(navigation_sidebar_t *sidebar, bool available, bool fetching, int weather_code, bool is_day);

#ifdef __cplusplus
}
#endif

#endif /* LVGL_UI_NAVIGATION_SIDEBAR_H */
