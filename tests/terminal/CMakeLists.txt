include("${CMAKE_CURRENT_LIST_DIR}/../../components/common/cmake/project_config.cmake")

set(sources
    "src/terminal_tests.c"
    "src/terminal_test_common.c"
    "src/terminal_command.c"
    "src/terminal_log.c"
)

sibos_config_get(TERMINAL_TESTS_ENABLE SIBOS_CFG_TERMINAL_TESTS_ENABLE)
sibos_config_get(TERMINAL_TESTS_INA226 SIBOS_CFG_TERMINAL_TESTS_INA226)
sibos_config_get(TERMINAL_TESTS_DS3231 SIBOS_CFG_TERMINAL_TESTS_DS3231)
sibos_config_get(TERMINAL_TESTS_DS18B20 SIBOS_CFG_TERMINAL_TESTS_DS18B20)
sibos_config_get(TERMINAL_TESTS_SD_CARD SIBOS_CFG_TERMINAL_TESTS_SD_CARD)
sibos_config_get(TERMINAL_TESTS_PZEM004T SIBOS_CFG_TERMINAL_TESTS_PZEM004T)
sibos_config_get(TERMINAL_TESTS_PZEM017 SIBOS_CFG_TERMINAL_TESTS_PZEM017)

if(SIBOS_CFG_TERMINAL_TESTS_ENABLE)
    if(SIBOS_CFG_TERMINAL_TESTS_INA226)
        list(APPEND sources "src/ina226_test.c")
    endif()
    if(SIBOS_CFG_TERMINAL_TESTS_DS3231)
        list(APPEND sources "src/ds3231_test.c")
    endif()
    if(SIBOS_CFG_TERMINAL_TESTS_DS18B20)
        list(APPEND sources "src/ds18b20_test.c")
    endif()
    if(SIBOS_CFG_TERMINAL_TESTS_SD_CARD)
        list(APPEND sources "src/sd_card_test.c")
    endif()
    if(SIBOS_CFG_TERMINAL_TESTS_PZEM004T)
        list(APPEND sources "src/pzem004t_test.c")
    endif()
    if(SIBOS_CFG_TERMINAL_TESTS_PZEM017)
        list(APPEND sources "src/pzem017_test.c")
    endif()
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES common sensors storage control sys_mon freertos esp_timer log esp_hw_support
    PRIV_REQUIRES ds18b20 onewire_bus esp_driver_rmt telemetry wifi_manager lwip lvgl_ui
)
