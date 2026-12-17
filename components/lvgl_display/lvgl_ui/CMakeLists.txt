set(master
    lvgl_master.c
    lvgl_mem_psram_allocator.c
)

set(screens
    ui_hello.cpp
    dashboard_screen.c
    weather_screen.c
    battery_screen.c
    charging_screen.c
    discharging_screen.c
    file_manager_screen.c
    logged_users_screen.c
    firmware_screen.c
    terminal_screen.c
)

set(widgets
    insert_wifi.c
    top_panel.c
    top_panel/top_panel_config.c
    top_panel/rtc_editor.c
    top_panel/temperature_source.c
    chart_gradient.c
    ui_components.c
    ui_theme.c
    ui_time_format.c
    ui_language.c
    status_bar.c
    pull_tab.c
    navigation_sidebar.c
    weather_twemoji.c
)

list(TRANSFORM master PREPEND "src/")
list(TRANSFORM screens PREPEND "src/screens/")
list(TRANSFORM widgets PREPEND "src/widgets/")

idf_component_register(
    SRCS ${master} ${screens} ${widgets}
    INCLUDE_DIRS "include"
    REQUIRES common control LVGL_copy lvgl_graphics custom_fonts sensors storage telemetry wifi_manager web_server terminal heap esp_hw_support nvs_flash app_update
)

# LVGL and lvgl_ui are mutually dependent static libraries. Force extraction
# of the custom allocator object when this allocator mode is selected, even
# when LVGL's archive is scanned before lvgl_ui's archive.
if(CONFIG_LV_USE_CUSTOM_MALLOC)
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,-u,lv_mem_init")
endif()
