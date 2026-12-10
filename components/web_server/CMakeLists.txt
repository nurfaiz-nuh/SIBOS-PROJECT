include("${CMAKE_CURRENT_LIST_DIR}/../common/cmake/project_config.cmake")

sibos_config_get(WEB_SERVER_ENABLE SIBOS_CFG_WEB_SERVER_ENABLE)

if(SIBOS_CFG_WEB_SERVER_ENABLE)
    set(web_server_source
        "src/web_server.c"
        "src/web_auth.c"
        "src/web_flash_files.c"
    )
    if(CONFIG_OPEN_METEO_WEATHER_ENABLE)
        list(APPEND web_server_source "src/web_weather.c")
    endif()

    set(web_server_embedded_assets
        "${CMAKE_CURRENT_LIST_DIR}/../../website/index.html"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/css/style.css"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/app.js"
    )

    set(web_server_embedded_binary_assets
        "${CMAKE_CURRENT_LIST_DIR}/../../website/favicon.png"
    )
else()
    set(web_server_source "src/web_server_stub.c")
    set(web_server_embedded_assets)
    set(web_server_embedded_binary_assets)
endif()

idf_component_register(
    SRCS ${web_server_source}
    INCLUDE_DIRS "include"
    EMBED_TXTFILES ${web_server_embedded_assets}
    EMBED_FILES ${web_server_embedded_binary_assets}
    REQUIRES
        esp_common
        wifi_manager
        control
        terminal
        esp_event
        esp_netif
        esp_wifi
        esp_http_server
        esp_driver_gpio
    PRIV_REQUIRES
        common
        algorithm
        sensors
        storage
        telemetry
        esp_timer
        mbedtls
        nvs_flash
        sys_mon
)
