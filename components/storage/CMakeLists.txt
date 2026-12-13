include("${CMAKE_CURRENT_LIST_DIR}/../common/cmake/project_config.cmake")

sibos_config_get(DEVICES_ENABLE_SD_CARD SIBOS_CFG_DEVICES_ENABLE_SD_CARD)

set(storage_sources
    "src/storage_manager.c"
)

set(storage_private_requires
    fatfs
    esp_timer
    esp_driver_gpio
    esp_driver_spi
    esp_driver_sdspi
)

set(storage_private_include_dirs)

if(SIBOS_CFG_DEVICES_ENABLE_SD_CARD)
    list(APPEND storage_sources "src/sd_card.c")
    list(APPEND storage_sources "src/sd_shared_rgb_led.c")

    list(APPEND storage_private_requires espressif__led_strip)
    list(APPEND storage_private_requires esp_driver_rmt)

    # The project manifest installs this managed component as
    # espressif__led_strip. Resolve its actual directory rather than assuming
    # the package alias is a CMake include dependency of this component.
    idf_component_get_property(LED_STRIP_COMPONENT_DIR espressif__led_strip COMPONENT_DIR)
    if(NOT LED_STRIP_COMPONENT_DIR)
        message(FATAL_ERROR "SD shared RGB LED requires espressif__led_strip")
    endif()
    list(APPEND storage_private_include_dirs "${LED_STRIP_COMPONENT_DIR}/include")
    idf_component_get_property(ESP_DRIVER_RMT_COMPONENT_DIR esp_driver_rmt COMPONENT_DIR)
    if(NOT ESP_DRIVER_RMT_COMPONENT_DIR)
        message(FATAL_ERROR "SD shared RGB LED requires esp_driver_rmt")
    endif()
    list(APPEND storage_private_include_dirs "${ESP_DRIVER_RMT_COMPONENT_DIR}/include")
    idf_component_get_property(ESP_HAL_RMT_COMPONENT_DIR esp_hal_rmt COMPONENT_DIR)
    if(NOT ESP_HAL_RMT_COMPONENT_DIR)
        message(FATAL_ERROR "SD shared RGB LED requires esp_hal_rmt")
    endif()
    list(APPEND storage_private_include_dirs "${ESP_HAL_RMT_COMPONENT_DIR}/include" "${ESP_HAL_RMT_COMPONENT_DIR}/esp32s3/include")
endif()

idf_component_register(
    SRCS ${storage_sources}
    INCLUDE_DIRS "include"
    REQUIRES
        common
        nvs_flash
        sdmmc
        littlefs
    PRIV_INCLUDE_DIRS ${storage_private_include_dirs}
    PRIV_REQUIRES ${storage_private_requires}
)
