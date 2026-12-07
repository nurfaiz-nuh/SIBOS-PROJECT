include("${CMAKE_CURRENT_LIST_DIR}/../../components/common/cmake/project_config.cmake")

set(sources
    "src/graphics_tests.c"
    "src/graphics_test_common.c"
)

sibos_config_get(GRAPHICS_TESTS_ENABLE SIBOS_CFG_GRAPHICS_TESTS_ENABLE)
sibos_config_get(GRAPHICS_TESTS_COLOR SIBOS_CFG_GRAPHICS_TESTS_COLOR)
sibos_config_get(GRAPHICS_TESTS_CURSOR SIBOS_CFG_GRAPHICS_TESTS_CURSOR)
sibos_config_get(GRAPHICS_TESTS_TOUCH SIBOS_CFG_GRAPHICS_TESTS_TOUCH)

if(SIBOS_CFG_GRAPHICS_TESTS_ENABLE)
    if(SIBOS_CFG_GRAPHICS_TESTS_COLOR)
        list(APPEND sources "src/color_test.c")
    endif()
    if(SIBOS_CFG_GRAPHICS_TESTS_CURSOR)
        list(APPEND sources "src/cursor_test.c")
    endif()
    if(SIBOS_CFG_GRAPHICS_TESTS_TOUCH)
        list(APPEND sources "src/touch_test.c")
    endif()
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES common lvgl_copy
)
