include("${CMAKE_CURRENT_LIST_DIR}/../common/cmake/project_config.cmake")

sibos_config_get(STORAGE_TELEMETRY_ENABLE SIBOS_CFG_STORAGE_TELEMETRY_ENABLE)

idf_component_register(
    SRCS "src/telemetry_logger.c"
         "src/telemetry_history.c"
    INCLUDE_DIRS "include"
    REQUIRES
        common
        sensors
        storage
        freertos
    PRIV_REQUIRES
        esp_timer
        esp_hw_support
)
