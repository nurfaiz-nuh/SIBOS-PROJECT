include("${CMAKE_CURRENT_LIST_DIR}/../../components/common/cmake/project_config.cmake")

set(sources
    "src/graphics_tests.c"
    "src/graphics_test_common.c"
)

sibos_config_get(GRAPHICS_TESTS_ENABLE SIBOS_CFG_GRAPHICS_TESTS_ENABLE)
sibos_config_get(GRAPHICS_TESTS_COLOR SIBOS_CFG_GRAPHICS_TESTS_COLOR)
sibos_config_get(GRAPHICS_TESTS_GRAYSCALE SIBOS_CFG_GRAPHICS_TESTS_GRAYSCALE)
sibos_config_get(GRAPHICS_TESTS_DARK_GRAYSCALE SIBOS_CFG_GRAPHICS_TESTS_DARK_GRAYSCALE)
sibos_config_get(GRAPHICS_TESTS_CURSOR SIBOS_CFG_GRAPHICS_TESTS_CURSOR)

set(required_components common LVGL_copy lvgl_graphics)

if(SIBOS_CFG_GRAPHICS_TESTS_ENABLE)
    if(SIBOS_CFG_GRAPHICS_TESTS_COLOR)
        list(APPEND sources "src/color_test.c")
    endif()
    if(SIBOS_CFG_GRAPHICS_TESTS_GRAYSCALE)
        list(APPEND sources "src/grayscale_test.c")
    endif()
    if(SIBOS_CFG_GRAPHICS_TESTS_DARK_GRAYSCALE)
        list(APPEND sources "src/dark_grayscale_test.c")
    endif()
    if(SIBOS_CFG_GRAPHICS_TESTS_CURSOR)
        list(APPEND sources "src/cursor_test.c")
    endif()

    list(APPEND sources "src/font_test.c")
    list(APPEND required_components custom_fonts)
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES ${required_components}
)
