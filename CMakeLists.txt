cmake_minimum_required(VERSION 3.22)

# Keep the developer test suites as independent ESP-IDF components. Their
# source lists and dependencies are still controlled by each suite's Kconfig.
set(EXTRA_COMPONENT_DIRS
    # LVGL display components are grouped here for a single display subsystem.
    "${CMAKE_CURRENT_LIST_DIR}/components/lvgl_display/lvgl_graphics"
    "${CMAKE_CURRENT_LIST_DIR}/components/lvgl_display/lvgl_ui"
    "${CMAKE_CURRENT_LIST_DIR}/tests/graphics"
    "${CMAKE_CURRENT_LIST_DIR}/tests/terminal"
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(lvgl_wifi)
