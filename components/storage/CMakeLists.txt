idf_component_register(
    SRCS "src/storage_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES sensors fatfs nvs_flash web_server
    PRIV_REQUIRES common
)
