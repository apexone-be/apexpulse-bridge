#include "wifi_station.h"

#include <stdbool.h>
#include <string.h>

#include "bridge_discovery.h"
#include "config.h"
#include "diagnostics.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static const char *TAG = "wifi";
static EventGroupHandle_t wifi_events;
static const EventBits_t WIFI_CONNECTED_BIT = BIT0;
static bool reconnect_pending;

static void wifi_event_handler(void *argument, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)argument;

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(wifi_events, WIFI_CONNECTED_BIT);
        reconnect_pending = true;
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_WIFI_DISCONNECT);
        ESP_LOGW(TAG, "Wi-Fi disconnected; reconnecting");
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *got_ip = event_data;
        const bool reconnected = reconnect_pending;
        if (reconnect_pending) {
            bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_WIFI_RECONNECT);
            ESP_LOGI(TAG, "Wi-Fi reconnected, address=" IPSTR,
                     IP2STR(&got_ip->ip_info.ip));
            reconnect_pending = false;
        } else {
            ESP_LOGI(TAG, "Wi-Fi connected, address=" IPSTR,
                     IP2STR(&got_ip->ip_info.ip));
        }
        bridge_discovery_log_network(reconnected, &got_ip->ip_info.ip);
        xEventGroupSetBits(wifi_events, WIFI_CONNECTED_BIT);
    }
}

esp_err_t wifi_station_connect(void)
{
    wifi_events = xEventGroupCreate();
    if (wifi_events == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "initialize network interface");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG,
                        "create default event loop");
    if (esp_netif_create_default_wifi_sta() == NULL) {
        return ESP_FAIL;
    }

    const wifi_init_config_t initialization = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&initialization), TAG, "initialize Wi-Fi");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                   wifi_event_handler, NULL),
                        TAG, "register Wi-Fi event handler");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                   wifi_event_handler, NULL),
                        TAG, "register IP event handler");

    wifi_config_t configuration = {0};
    strlcpy((char *)configuration.sta.ssid, APEXPULSE_WIFI_SSID,
            sizeof(configuration.sta.ssid));
    strlcpy((char *)configuration.sta.password, APEXPULSE_WIFI_PASSWORD,
            sizeof(configuration.sta.password));

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "set station mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &configuration), TAG,
                        "set station configuration");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start Wi-Fi");

    ESP_LOGI(TAG, "Connecting to SSID %s", APEXPULSE_WIFI_SSID);
    xEventGroupWaitBits(wifi_events, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE,
                        portMAX_DELAY);
    return ESP_OK;
}
