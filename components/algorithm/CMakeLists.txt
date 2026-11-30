idf_component_register(
    SRCS "src/battery_estimator.c" "src/battery_profiles.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
)
