idf_component_register(
    SRCS "main.c" "sensors.c" "display.c" "alarm.c" "web_server.c"
    INCLUDE_DIRS "."
    REQUIRES driver nvs_flash esp_timer esp_http_server esp_wifi
)
