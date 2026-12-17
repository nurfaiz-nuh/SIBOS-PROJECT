file(GLOB font_sources "src/inter_*.c")
list(APPEND font_sources "src/material_symbols_weather_20.c"
                         "src/material_symbols_humidity_20.c"
                         "src/material_symbols_terminal_20.c"
                         "src/material_symbols_sidebar_20.c"
                         "src/material_symbols_folder_open_20.c"
                         "src/material_symbols_memory_20.c"
                         "src/terminal_monospace_09.c")

idf_component_register(
    SRCS "src/custom_fonts.c" ${font_sources}
    INCLUDE_DIRS "include"
    REQUIRES LVGL_copy
)
