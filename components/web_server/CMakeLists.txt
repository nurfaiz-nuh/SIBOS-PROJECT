if(CONFIG_WEB_SERVER_ENABLE)
    set(web_server_source "src/web_server.c")
    set(web_server_embedded_assets
        "${CMAKE_CURRENT_LIST_DIR}/../../website/index.html"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/css/style.css"
        "${CMAKE_CURRENT_LIST_DIR}/../../website/js/app.js"
    )
else()
    set(web_server_source "src/web_server_stub.c")
    set(web_server_embedded_assets)
endif()

idf_component_register(
    SRCS ${web_server_source}
    INCLUDE_DIRS "include"
    # Editable project-level files are embedded only when this server is enabled.
    EMBED_TXTFILES ${web_server_embedded_assets}
    REQUIRES
        esp_common
        wifi_manager
        esp_event
        esp_netif
        esp_wifi
        esp_http_server
        esp_driver_gpio
    PRIV_REQUIRES
        common
        sensors
        esp_timer
)
