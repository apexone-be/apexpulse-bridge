#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "bridge_discovery.h"
#include "diagnostics.h"
#include "modbus_proxy_app.h"
#include "wifi_station.h"

static const char *TAG = "apexpulse_bridge";

void app_main(void)
{
    esp_err_t error = nvs_flash_init();
    if (error == ESP_ERR_NVS_NO_FREE_PAGES || error == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        error = nvs_flash_init();
    }
    ESP_ERROR_CHECK(error);

    ESP_ERROR_CHECK(bridge_diagnostics_start());
    if (bridge_discovery_initialize() != ESP_OK) {
        ESP_LOGW(TAG, "Stable Bridge identity and mDNS are unavailable");
    }
    ESP_LOGI(TAG, "Starting APEXpulse Bridge Modbus TCP proxy");
    ESP_ERROR_CHECK(wifi_station_connect());
    ESP_ERROR_CHECK(modbus_proxy_start());
    if (bridge_discovery_start() != ESP_OK) {
        ESP_LOGW(TAG, "mDNS discovery is unavailable; Modbus proxy will continue");
    }
}
