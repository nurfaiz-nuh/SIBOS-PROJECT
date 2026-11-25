set(screens
    ui_hello.cpp
    touch_test.c
    top_panel.c
)
set(widgets
    insert_wifi.c
)

list(TRANSFORM screens PREPEND "src/screens/")
list(TRANSFORM widgets PREPEND "src/widgets/")

idf_component_register(
    SRCS ${screens} ${widgets}
    INCLUDE_DIRS "include"
    REQUIRES lvgl
)
