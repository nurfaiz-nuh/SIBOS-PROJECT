cmake_minimum_required(VERSION 3.22)

# Keep the developer test suites as independent ESP-IDF components. Their
# source lists and dependencies follow the selected Kconfig or macro source.
set(EXTRA_COMPONENT_DIRS
    # LVGL display components are grouped here for a single display subsystem.
    "${CMAKE_CURRENT_LIST_DIR}/components/lvgl_display/lvgl_graphics"
    "${CMAKE_CURRENT_LIST_DIR}/components/lvgl_display/lvgl_ui"
    "${CMAKE_CURRENT_LIST_DIR}/tests/graphics"
    "${CMAKE_CURRENT_LIST_DIR}/tests/terminal"
)

# The preset selects only the SIBOS application-configuration source.
# ESP-IDF, target, display backend, and physical/virtual choices remain Kconfig.
set(SIBOS_CONFIG_SOURCE "KCONFIG" CACHE STRING
    "SIBOS application configuration source: KCONFIG or MACROS")
set_property(CACHE SIBOS_CONFIG_SOURCE PROPERTY STRINGS KCONFIG MACROS)
string(TOUPPER "${SIBOS_CONFIG_SOURCE}" SIBOS_CONFIG_SOURCE_NORMALIZED)

if(SIBOS_CONFIG_SOURCE_NORMALIZED STREQUAL "KCONFIG")
    set(SIBOS_CONFIG_SOURCE_VALUE 0)
elseif(SIBOS_CONFIG_SOURCE_NORMALIZED STREQUAL "MACROS")
    set(SIBOS_CONFIG_SOURCE_VALUE 1)
else()
    message(FATAL_ERROR
        "Invalid SIBOS_CONFIG_SOURCE='${SIBOS_CONFIG_SOURCE}'. "
        "Use KCONFIG or MACROS.")
endif()

# Load project-owned config helpers before component CMakeLists are evaluated.
set(SIBOS_PROJECT_ROOT "${CMAKE_CURRENT_LIST_DIR}")
include("${SIBOS_PROJECT_ROOT}/components/common/cmake/project_config.cmake")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${SIBOS_PROJECT_ROOT}/components/common/include/project_build_config.h")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Export the preset choice into ESP-IDF's script-mode requirements scan and
# compiler definitions. The header consumes this same value in C/C++.
idf_build_set_property(SIBOS_CONFIG_SOURCE "${SIBOS_CONFIG_SOURCE_NORMALIZED}")
idf_build_set_property(
    COMPILE_DEFINITIONS "SIBOS_CONFIG_SOURCE=${SIBOS_CONFIG_SOURCE_VALUE}" APPEND)

message(STATUS "[SIBOS] Preset application configuration source: ${SIBOS_CONFIG_SOURCE_NORMALIZED}")
project(lvgl_wifi)
