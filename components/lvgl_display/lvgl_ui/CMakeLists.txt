set(master
    lvgl_master.c
)

set(screens
    ui_hello.cpp
    touch_test.c
    dashboard_screen.c
    battery_screen.c
    charging_screen.c
    discharging_screen.c
    file_manager_screen.c
    logged_users_screen.c
)

set(widgets
    insert_wifi.c
    top_panel.c
    top_panel/top_panel_config.c
    top_panel/rtc_editor.c
    top_panel/temperature_source.c
    ui_components.c
    ui_theme.c
    ui_time_format.c
    status_bar.c
    pull_tab.c
    navigation_sidebar.c
)

list(TRANSFORM master PREPEND "src/")
list(TRANSFORM screens PREPEND "src/screens/")
list(TRANSFORM widgets PREPEND "src/widgets/")

idf_component_register(
    SRCS ${master} ${screens} ${widgets}
    INCLUDE_DIRS "include"
    REQUIRES lvgl sensors wifi_manager web_server
)
