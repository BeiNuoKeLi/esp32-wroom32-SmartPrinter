idf_component_register(
    SRCS "main.c" "sensors.c" "display.c" "alarm.c"
    INCLUDE_DIRS "."
    REQUIRES driver nvs_flash esp_timer
)
