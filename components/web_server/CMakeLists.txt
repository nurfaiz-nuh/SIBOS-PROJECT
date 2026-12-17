include("${CMAKE_CURRENT_LIST_DIR}/../common/cmake/project_config.cmake")

sibos_config_get(WEB_SERVER_ENABLE SIBOS_CFG_WEB_SERVER_ENABLE)

if(SIBOS_CFG_WEB_SERVER_ENABLE)
    set(web_server_source
        "src/web_server.c"
        "src/web_auth.c"
        "src/web_ota.c"
        "src/web_flash_files.c"
    )
    if(CONFIG_OPEN_METEO_WEATHER_ENABLE)
        list(APPEND web_server_source "src/web_weather.c")
    endif()

    # Source files stay modular; CSS and JavaScript are combined into their
    # existing embedded bundles. The small Font Awesome solid font is served
    # separately from a local embedded binary asset.
    set(web_server_css_sources
        "${CMAKE_CURRENT_LIST_DIR}/../../website/css/fontawesome.css"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/css/base-dashboard.css"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/css/clients-storage.css"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/css/theme-components.css"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/css/accounts.css"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/css/terminal-storage.css"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/css/weather.css"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/css/firmware.css"
    )
    set(web_server_js_sources
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/core.js"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/weather.js"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/dashboard.js"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/storage.js"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/clients.js"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/accounts.js"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/controls-auth.js"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/terminal.js"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/firmware.js"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/app.js"
    )

    set(web_server_font_asset
        "${CMAKE_CURRENT_LIST_DIR}/../../website/webfonts/fa-solid-900.woff2"
    )
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        ${web_server_css_sources} ${web_server_js_sources} ${web_server_font_asset}
    )

    set(web_server_generated_css "${CMAKE_CURRENT_BINARY_DIR}/style.css")
    file(WRITE "${web_server_generated_css}" "")
    foreach(source_file IN LISTS web_server_css_sources)
        file(READ "${source_file}" source_content)
        file(APPEND "${web_server_generated_css}" "${source_content}")
    endforeach()

    set(web_server_generated_js "${CMAKE_CURRENT_BINARY_DIR}/app.js")
    file(WRITE "${web_server_generated_js}" "(() => {\n")
    foreach(source_file IN LISTS web_server_js_sources)
        file(READ "${source_file}" source_content)
        file(APPEND "${web_server_generated_js}" "${source_content}")
    endforeach()
    file(APPEND "${web_server_generated_js}" "})();\n")

    set(web_server_embedded_assets
        "${CMAKE_CURRENT_LIST_DIR}/../../website/index.html"
        "${web_server_generated_css}"
        "${web_server_generated_js}"
    )

    set(web_server_embedded_binary_assets
        "${CMAKE_CURRENT_LIST_DIR}/../../website/favicon.png"
        ${web_server_font_asset}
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
        app_update
        esp_partition
)
