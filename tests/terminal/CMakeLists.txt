set(sources
    "src/terminal_tests.c"
    "src/terminal_test_common.c"
    "src/terminal_command.c"
)

if(CONFIG_TERMINAL_TESTS_ENABLE)
    if(CONFIG_TERMINAL_TESTS_INA226)
        list(APPEND sources "src/ina226_test.c")
    endif()
    if(CONFIG_TERMINAL_TESTS_DS3231)
        list(APPEND sources "src/ds3231_test.c")
    endif()
    if(CONFIG_TERMINAL_TESTS_SD_CARD)
        list(APPEND sources "src/sd_card_test.c")
    endif()
    if(CONFIG_TERMINAL_TESTS_PZEM004T)
        list(APPEND sources "src/pzem004t_test.c")
    endif()
    if(CONFIG_TERMINAL_TESTS_PZEM017)
        list(APPEND sources "src/pzem017_test.c")
    endif()
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES devices freertos esp_timer
)
