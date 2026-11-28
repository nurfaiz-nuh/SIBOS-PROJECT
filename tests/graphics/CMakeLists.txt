set(sources
    "src/graphics_tests.c"
    "src/graphics_test_common.c"
    "src/color_test.c"
)

if(CONFIG_GRAPHICS_TESTS_ENABLE)
    if(CONFIG_GRAPHICS_TESTS_COLOR)
        list(APPEND sources "src/color_test.c")
    endif()
    if(CONFIG_GRAPHICS_TESTS_CURSOR)
        list(APPEND sources "src/cursor_test.c")
    endif()
    if(CONFIG_GRAPHICS_TESTS_TOUCH)
        list(APPEND sources "src/touch_test.c")
    endif()
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES lvgl
)
