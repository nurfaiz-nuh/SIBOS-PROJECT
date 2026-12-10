include("${CMAKE_CURRENT_LIST_DIR}/../common/cmake/project_config.cmake")

sibos_config_get(STORAGE_TELEMETRY_ENABLE SIBOS_CFG_STORAGE_TELEMETRY_ENABLE)

# ESP-IDF resolves component requirements before CONFIG_* is available.
# Keep HTTP/TLS requirements declared; gate only the optional implementation source.
set(telemetry_sources
    "src/telemetry_logger.c"
    "src/telemetry_history.c"
)
if(CONFIG_OPEN_METEO_WEATHER_ENABLE)
    list(APPEND telemetry_sources "src/telemetry_weather.c")
endif()

idf_component_register(
    SRCS ${telemetry_sources}
    INCLUDE_DIRS "include"
    REQUIRES
        common
        sensors
        storage
        freertos
        esp_http_client
        mbedtls
    PRIV_REQUIRES
        esp_timer
        esp_hw_support
)
