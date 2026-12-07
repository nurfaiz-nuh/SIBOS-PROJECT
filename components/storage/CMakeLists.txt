include("${CMAKE_CURRENT_LIST_DIR}/../common/cmake/project_config.cmake")

sibos_config_get(DEVICES_ENABLE_SD_CARD SIBOS_CFG_DEVICES_ENABLE_SD_CARD)

set(storage_sources
    "src/storage_manager.c"
)

if(SIBOS_CFG_DEVICES_ENABLE_SD_CARD)
    list(APPEND storage_sources "src/sd_card.c")
endif()

idf_component_register(
    SRCS ${storage_sources}
    INCLUDE_DIRS "include"
    REQUIRES
        common
        nvs_flash
        sdmmc
        littlefs
    PRIV_REQUIRES
        fatfs
        esp_timer
        esp_driver_gpio
        esp_driver_spi
        esp_driver_sdspi
)
