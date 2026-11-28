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

if(CONFIG_DEVICES_ENABLE_INA226 OR CONFIG_DEVICES_ENABLE_DS3231)
    list(APPEND sources "src/devices_bus.c")
endif()

if(CONFIG_DEVICES_ENABLE_INA226)
    list(APPEND sources "src/ina226_device.c")
endif()

if(CONFIG_DEVICES_ENABLE_DS3231)
    list(APPEND sources "src/ds3231_device.c")
endif()

if(CONFIG_DEVICES_ENABLE_SD_CARD)
    list(APPEND sources "src/sd_card.c")
endif()

if(CONFIG_DEVICES_ENABLE_PZEM004T OR CONFIG_DEVICES_ENABLE_PZEM017)
    list(APPEND sources "src/pzem_common.c")
endif()

if(CONFIG_DEVICES_ENABLE_PZEM004T)
    list(APPEND sources "src/pzem004t.c")
endif()

if(CONFIG_DEVICES_ENABLE_PZEM017)
    list(APPEND sources "src/pzem017.c")
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "header"
    REQUIRES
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
)

# main.h is the board's single source of truth. Components cannot depend on
# the special ESP-IDF main component, so expose its include path privately.
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_SOURCE_DIR}/main/include")
