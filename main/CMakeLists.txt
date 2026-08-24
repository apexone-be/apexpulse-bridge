idf_component_register(
    SRCS "app_main.c" "diagnostics.c" "wifi_station.c" "modbus_proxy_app.c"
    INCLUDE_DIRS "."
    REQUIRES esp_event esp_netif esp_system esp_timer esp_wifi lwip nvs_flash
             modbus_proxy_core
)
