set(sources
    main.cpp
    core0_task.c
    core1_task.cpp
)

list(TRANSFORM sources PREPEND "src/")

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES
        common
        control
        sensors
        storage
        telemetry
        wifi_manager
        web_server
        graphics
        terminal
        lvgl_ui
        lvgl_graphics
        app_update
        esp_timer
)
