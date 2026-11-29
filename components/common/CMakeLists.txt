# Shared, project-wide definitions (board wiring, common types and helpers).
idf_component_register(
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_gpio
)
