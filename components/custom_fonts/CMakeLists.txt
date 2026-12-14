file(GLOB font_sources "src/inter_*.c")

idf_component_register(
    SRCS "src/custom_fonts.c" ${font_sources}
    INCLUDE_DIRS "include"
    REQUIRES LVGL_copy
)
