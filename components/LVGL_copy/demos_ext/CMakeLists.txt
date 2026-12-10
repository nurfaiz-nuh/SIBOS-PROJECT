# Additional LVGL demos compiled as part of the LVGL component.
# Included from env_support/cmake/esp.cmake; do not register a second
# ESP-IDF component or add a dependency on LVGL_copy itself.

set(LV_DEMOS_EXT_SOURCES "")
set(LV_DEMOS_EXT_DEFINITIONS "")

set(LV_DEMOS_EXT_FEATURES
    FLEX_LAYOUT
    TRANSFORM
    SCROLL
    MULTILANG
    EBIKE
    HIGH_RES
    SMARTWATCH
)

foreach(FEATURE IN LISTS LV_DEMOS_EXT_FEATURES)
    if(CONFIG_LV_DEMOS_ENABLE_${FEATURE})
        if(FEATURE STREQUAL "FLEX_LAYOUT")
            set(DEMO_DIR "flex_layout")
        elseif(FEATURE STREQUAL "MULTILANG")
            set(DEMO_DIR "multilang")
        elseif(FEATURE STREQUAL "HIGH_RES")
            set(DEMO_DIR "high_res")
        else()
            string(TOLOWER "${FEATURE}" DEMO_DIR)
        endif()

        file(GLOB_RECURSE DEMO_SOURCES CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_LIST_DIR}/src/${DEMO_DIR}/*.c"
        )
        list(APPEND LV_DEMOS_EXT_SOURCES ${DEMO_SOURCES})
        list(APPEND LV_DEMOS_EXT_DEFINITIONS "LV_USE_DEMO_${FEATURE}=1")
    endif()
endforeach()
