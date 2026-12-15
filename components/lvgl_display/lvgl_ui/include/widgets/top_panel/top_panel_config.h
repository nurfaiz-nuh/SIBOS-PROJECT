#ifndef TOP_PANEL_CONFIG_H
#define TOP_PANEL_CONFIG_H

#include <stdbool.h>

#include "lvgl.h"
#include "widgets/insert_wifi.h"
#include "widgets/ui_theme.h"
#include "widgets/ui_language.h"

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

/** Apply a theme mode on the LVGL-owning core and synchronize its switch. */
void top_panel_config_set_theme_mode(ui_theme_mode_t mode);

/** Apply a language on the LVGL-owning core and synchronize its switch. */
bool top_panel_config_set_language(ui_language_t language);

#ifdef __cplusplus
}
#endif

#endif /* TOP_PANEL_CONFIG_H */
