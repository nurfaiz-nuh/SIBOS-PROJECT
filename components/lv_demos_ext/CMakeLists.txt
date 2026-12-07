set(LV_DEMOS_SOURCES "")

set(LV_DEMOS_FEATURES
    FLEX_LAYOUT
    TRANSFORM
    SCROLL
    MULTILANG
    EBIKE
    HIGH_RES
    SMARTWATCH
)
foreach(FEATURE IN LISTS LV_DEMOS_FEATURES)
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

        file(GLOB_RECURSE DEMO_SOURCES
            "${CMAKE_CURRENT_LIST_DIR}/src/${DEMO_DIR}/*.c"
        )
        list(APPEND LV_DEMOS_SOURCES ${DEMO_SOURCES})
    endif()
endforeach()

idf_component_register(
    SRCS ${LV_DEMOS_SOURCES}
    INCLUDE_DIRS "." "src"
    REQUIRES LVGL_copy
)

foreach(FEATURE IN LISTS LV_DEMOS_FEATURES)
    if(CONFIG_LV_DEMOS_ENABLE_${FEATURE})
        target_compile_definitions(${COMPONENT_LIB} PUBLIC
            LV_USE_DEMO_${FEATURE}=1
        )
    endif()
endforeach()
