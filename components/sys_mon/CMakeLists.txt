idf_component_register(
    SRCS "src/sys_mon.c"
    INCLUDE_DIRS "include"
    REQUIRES heap nvs_flash littlefs spi_flash esp_timer freertos storage
)
