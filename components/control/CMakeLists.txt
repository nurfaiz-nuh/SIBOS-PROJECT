idf_component_register(
    SRCS "src/control_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES
        common
        freertos
        esp_driver_gpio
        esp_timer
)
