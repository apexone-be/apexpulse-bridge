idf_component_register(
    SRCS "app_main.c" "bridge_discovery.c" "diagnostics.c" "wifi_station.c"
         "modbus_proxy_app.c"
    INCLUDE_DIRS "."
    REQUIRES bridge_identity esp_event esp_hw_support esp_netif esp_system
             esp_timer esp_wifi lwip mdns nvs_flash modbus_proxy_core
)
