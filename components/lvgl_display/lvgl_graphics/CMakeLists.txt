# Sources are selected according to the display backend chosen in Kconfig.
set(sources
    "src/display_port.cpp"
    "src/lvgl_buffer_init.cpp"
    # The compatibility shim bridges LVGL descriptors to the S3 assembly API.
    "src/lv_draw_sw_asm_shim.c"
)

if(CONFIG_DISPLAY_PORT_BACKEND_QEMU)
    list(APPEND sources
        "src/qemu_disp_driver.cpp"
        "src/qemu_mouse_input.cpp"
    )
elseif(CONFIG_DISPLAY_PORT_BACKEND_LGFX)
    list(APPEND sources "src/lvgl_port.cpp")
    # lgfx_config.cpp is compiled into the lvgl_lib target below (not here)
    # so the LGFX constructor is resolved through REQUIRES LVGL_copy.
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES LVGL_copy common
    PRIV_REQUIRES esp_lcd esp_lcd_qemu_rgb esp_driver_uart esp_driver_gpio LGFX_copy ESP_LV_PORT_copy
)
# LVGL_copy also compiles for QEMU, so expose diagnostic gates regardless of backend.
idf_component_get_property(lvgl_lib "LVGL_copy" COMPONENT_LIB)
if(lvgl_lib)
    target_include_directories(${lvgl_lib} PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
    target_include_directories(${lvgl_lib} PRIVATE
        "${CMAKE_SOURCE_DIR}/components/common/include")
endif()

# During login profiling, wrap LVGL invalidation entry points so the display
# profiler can retain the source object before LVGL emits a display-level area.
if(CONFIG_DISPLAY_PORT_BACKEND_LGFX AND CONFIG_LV_USE_PROFILER)
    target_link_options(${COMPONENT_LIB} INTERFACE
        "LINKER:--wrap=lv_obj_invalidate"
        "LINKER:--wrap=lv_obj_invalidate_area"
    )
endif()

# GCC 15 emits a section-attribute warning for IDF's IRAM_ATTR (which uses
# __COUNTER__) when a function is declared and defined in different files.
# LVGL uses it extensively, and the project builds with -Werror.
idf_component_get_property(lvgl_lib "LVGL_copy" COMPONENT_LIB)
if(lvgl_lib)
    target_compile_options(${lvgl_lib} PRIVATE "-Wno-error=attributes")
endif()

if(CONFIG_DISPLAY_PORT_BACKEND_LGFX)
    # LVGL's LovyanGFX driver includes LV_LGFX_USER_INCLUDE (lgfx_config.hpp)
    # from inside the LVGL_copy component. Inject our include path and the
    # LovyanGFX headers into that target.
    idf_component_get_property(lvgl_lib "LVGL_copy" COMPONENT_LIB)
    idf_component_get_property(lgfx_lib "LGFX_copy" COMPONENT_LIB)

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
            message(WARNING "[display_port] LGFX_copy component target not found")
        endif()

        # The LGFX class constructor is referenced from lv_lovyan_gfx.cpp.
        # Build it as part of the LVGL archive so the reference is always
        # resolved regardless of component archive ordering.
        target_sources(${lvgl_lib} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/src/lgfx_config.cpp")
    else()
        message(WARNING "[display_port] Could not find LVGL_copy target")
    endif()

    if(NOT CONFIG_LV_LGFX_USER_INCLUDE STREQUAL "lgfx_config.hpp")
        message(WARNING
            "[display_port] CONFIG_LV_LGFX_USER_INCLUDE is "
            "\"${CONFIG_LV_LGFX_USER_INCLUDE}\" but the LGFX backend expects "
            "\"lgfx_config.hpp\".")
    endif()
endif()

# ESP32-S3 LVGL software-draw SIMD patch. The shim and custom macro header
# now live inside this graphics component alongside the display port.
set(LOCAL_PORT_PATH "${CMAKE_SOURCE_DIR}/components/ESP_LV_PORT_copy")

if(NOT EXISTS "${LOCAL_PORT_PATH}")
    message(WARNING "[lvgl_graphics] Local ESP LVGL port source not found; S3 SIMD patch is disabled.")
    return()
endif()

if(CONFIG_IDF_TARGET_ESP32S3)
    message(STATUS "[lvgl_graphics] Enabling ESP32-S3 LVGL SIMD assembly patch")

    # Keep this source list explicit. The CONFIGURE_DEPENDS glob check
    # was reporting a mismatch on every build in this WSL/Ninja tree.
    # Add newly introduced ESP32-S3 SIMD assembly files here deliberately.
    set(ASM_SRCS
        "${LOCAL_PORT_PATH}/src/lvgl9/simd/lv_color_blend_to_argb8888_esp32s3.S"
        "${LOCAL_PORT_PATH}/src/lvgl9/simd/lv_color_blend_to_rgb565_esp32s3.S"
        "${LOCAL_PORT_PATH}/src/lvgl9/simd/lv_color_blend_to_rgb888_esp32s3.S"
        "${LOCAL_PORT_PATH}/src/lvgl9/simd/lv_rgb565_blend_normal_to_rgb565_esp32s3.S"
        "${LOCAL_PORT_PATH}/src/lvgl9/simd/lv_rgb888_blend_normal_to_rgb888_esp32s3.S"
    )
    set(ASM_MACROS
        "${LOCAL_PORT_PATH}/src/lvgl9/simd/lv_macro_memcpy.S"
    )

    target_sources(${COMPONENT_LIB} PRIVATE ${ASM_SRCS} ${ASM_MACROS})

    # Force the assembly routines into the final link because LVGL reaches
    # several of them through macros rather than ordinary C references.
    set(FORCE_SYMBOLS
        "-u lv_color_blend_to_rgb565_shim"
        "-u lv_color_blend_to_rgb888_shim"
        "-u lv_rgb565_blend_normal_to_rgb565_shim"
        "-u lv_rgb888_blend_normal_to_rgb888_shim"
        "-u lv_color_blend_to_argb8888_esp"
        "-u lv_color_blend_to_rgb565_esp"
        "-u lv_color_blend_to_rgb888_esp"
        "-u lv_rgb565_blend_normal_to_rgb565_esp"
        "-u lv_rgb888_blend_normal_to_rgb888_esp"
    )

    foreach(symbol ${FORCE_SYMBOLS})
        set_property(TARGET ${COMPONENT_LIB} APPEND PROPERTY
            INTERFACE_LINK_LIBRARIES ${symbol})
    endforeach()

    # LVGL's software renderer includes this component's macro override.
    idf_component_get_property(lvgl_lib "LVGL_copy" COMPONENT_LIB)
    if(lvgl_lib)
        target_include_directories(${lvgl_lib} PUBLIC
            "${CMAKE_CURRENT_LIST_DIR}/include")
        message(STATUS "[lvgl_graphics] Injected SIMD shim header into LVGL")
    else()
        message(WARNING "[lvgl_graphics] Could not find LVGL_copy to inject SIMD header.")
    endif()
else()
    message(STATUS "[lvgl_graphics] Non-ESP32-S3 target; SIMD patch disabled.")
endif()
