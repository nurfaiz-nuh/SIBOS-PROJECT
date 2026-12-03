include("${CMAKE_CURRENT_LIST_DIR}/../common/cmake/project_config.cmake")

# Shared snapshot/monitor APIs are always present. Hardware-specific
# sources are selected by Kconfig. INA226 and DS3231 are project-local
# drivers and introduce no ESP Component Registry packages.
#
# Keep the ESP-IDF peripheral component requirements explicit here. Some
# public headers (device_monitor.h, devices_bus.h) expose UART/I2C/SD types,
# so these requirements also provide their include directories to dependents.
set(sources
    "src/device_data.c"
    "src/device_monitor.c"
)

sibos_config_get(DEVICES_ENABLE_INA226 SIBOS_CFG_DEVICES_ENABLE_INA226)
sibos_config_get(DEVICES_ENABLE_DS3231 SIBOS_CFG_DEVICES_ENABLE_DS3231)
sibos_config_get(DEVICES_ENABLE_SD_CARD SIBOS_CFG_DEVICES_ENABLE_SD_CARD)
sibos_config_get(DEVICES_ENABLE_PZEM004T SIBOS_CFG_DEVICES_ENABLE_PZEM004T)
sibos_config_get(DEVICES_ENABLE_PZEM017 SIBOS_CFG_DEVICES_ENABLE_PZEM017)

if(SIBOS_CFG_DEVICES_ENABLE_INA226 OR SIBOS_CFG_DEVICES_ENABLE_DS3231)
    list(APPEND sources "src/devices_bus.c")
endif()

if(SIBOS_CFG_DEVICES_ENABLE_INA226)
    list(APPEND sources "src/ina226_device.c")
endif()

if(SIBOS_CFG_DEVICES_ENABLE_DS3231)
    list(APPEND sources "src/ds3231_device.c")
endif()

if(SIBOS_CFG_DEVICES_ENABLE_SD_CARD)
    list(APPEND sources "src/sd_card.c")
endif()

if(SIBOS_CFG_DEVICES_ENABLE_PZEM004T OR SIBOS_CFG_DEVICES_ENABLE_PZEM017)
    list(APPEND sources "src/pzem_common.c")
endif()

if(SIBOS_CFG_DEVICES_ENABLE_PZEM004T)
    list(APPEND sources "src/pzem004t.c")
endif()

if(SIBOS_CFG_DEVICES_ENABLE_PZEM017)
    list(APPEND sources "src/pzem017.c")
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "header"
    REQUIRES
        common
        sys_mon
        algorithm
        freertos
        esp_driver_uart
        esp_driver_i2c
        sdmmc
    PRIV_REQUIRES
        esp_timer
        esp_driver_gpio
        esp_driver_spi
        esp_driver_sdspi
        fatfs
        esp_driver_tsens
        ds18b20
        onewire_bus
        esp_driver_rmt
)
