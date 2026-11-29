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
        sensors
        wifi_manager
        web_server
        graphics
        terminal
        lvgl_ui
        graphic_display_port
        esp_timer
)
