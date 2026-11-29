# Sources are selected according to the display backend chosen in Kconfig.
set(sources
    "src/display_port.cpp"
    "src/lvgl_buffer_init.cpp"
)

if(CONFIG_DISPLAY_PORT_BACKEND_QEMU)
    list(APPEND sources
        "src/qemu_disp_driver.cpp"
        "src/qemu_mouse_input.cpp"
    )
elseif(CONFIG_DISPLAY_PORT_BACKEND_LGFX)
    list(APPEND sources "src/lvgl_port.cpp")
    # lgfx_config.cpp is compiled into the lvgl_lib target below (not here)
    # so the LGFX constructor is resolved through REQUIRES lvgl.
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES lvgl common
    PRIV_REQUIRES esp_lcd esp_lcd_qemu_rgb esp_driver_uart LovyanGFX
)

# GCC 15 emits a section-attribute warning for IDF's IRAM_ATTR (which uses
# __COUNTER__) when a function is declared and defined in different files.
# LVGL uses it extensively, and the project builds with -Werror.
idf_component_get_property(lvgl_lib "lvgl__lvgl" COMPONENT_LIB)
if(lvgl_lib)
    target_compile_options(${lvgl_lib} PRIVATE "-Wno-error=attributes")
endif()

if(CONFIG_DISPLAY_PORT_BACKEND_LGFX)
    # LVGL's LovyanGFX driver includes LV_LGFX_USER_INCLUDE (lgfx_config.hpp)
    # from inside the lvgl__lvgl component. Inject our include path and the
    # LovyanGFX headers into that target.
    idf_component_get_property(lvgl_lib "lvgl__lvgl" COMPONENT_LIB)
    idf_component_get_property(lgfx_lib "LovyanGFX" COMPONENT_LIB)

    # The LVGL LovyanGFX translation unit includes lgfx_config.hpp, which
    # consumes board_config.h from the shared common component.
    set(board_config_include_dir "${CMAKE_SOURCE_DIR}/components/common/include")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${board_config_include_dir}")

    if(lvgl_lib)
        target_include_directories(${lvgl_lib} PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
        target_include_directories(${lvgl_lib} PRIVATE "${board_config_include_dir}")

        if(lgfx_lib)
            target_link_libraries(${lvgl_lib} PUBLIC ${lgfx_lib})
        else()
            message(WARNING "[display_port] LovyanGFX target not found")
        endif()

        # The LGFX class constructor is referenced from lv_lovyan_gfx.cpp.
        # Build it as part of the LVGL archive so the reference is always
        # resolved regardless of component archive ordering.
        target_sources(${lvgl_lib} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/src/lgfx_config.cpp")
    else()
        message(WARNING "[display_port] Could not find lvgl__lvgl target")
    endif()

    if(NOT CONFIG_LV_LGFX_USER_INCLUDE STREQUAL "lgfx_config.hpp")
        message(WARNING
            "[display_port] CONFIG_LV_LGFX_USER_INCLUDE is "
            "\"${CONFIG_LV_LGFX_USER_INCLUDE}\" but the LGFX backend expects "
            "\"lgfx_config.hpp\".")
    endif()
endif()
