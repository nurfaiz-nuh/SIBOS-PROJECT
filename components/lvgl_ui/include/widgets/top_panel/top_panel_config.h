#ifndef TOP_PANEL_CONFIG_H
#define TOP_PANEL_CONFIG_H

#include "lvgl.h"
#include "widgets/insert_wifi.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Create the configuration-center pages and start their live status refresh. */
void top_panel_config_create(lv_obj_t *parent,
                             simple_ui_connect_cb_t connect_cb);

/** Refresh the menu summaries and the existing top status bar. */
void top_panel_config_refresh(void);

/** Return to the configuration-center menu from a sub-page. */
void top_panel_config_show_main(void);

#ifdef __cplusplus
}
#endif

#endif /* TOP_PANEL_CONFIG_H */
