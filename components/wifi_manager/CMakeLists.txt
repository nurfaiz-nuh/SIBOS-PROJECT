# Keep these as component dependencies so the ESP-IDF component scan can
# resolve the public Wi-Fi headers before project Kconfig values are applied.
# SIBOS_CFG_WIFI_MANAGER_ENABLE controls whether the implementation initializes
# STA or compiles the disabled stub; it never enables Soft-AP mode.
idf_component_register(
    SRCS "src/wifi_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES
        esp_common
        log
    PRIV_REQUIRES
        common
        esp_event
        esp_netif
        esp_wifi
        esp_timer
        nvs_flash
)
