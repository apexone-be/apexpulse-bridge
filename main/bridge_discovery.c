#include "bridge_discovery.h"

#include <stdio.h>

#include "bridge_identity.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "mdns.h"
#include "modbus_proxy_app.h"

static const char *TAG = "discovery";
static bridge_identity_t bridge_identity;
static bool identity_available;
static bool mdns_started;

esp_err_t bridge_discovery_initialize(void)
{
    uint8_t factory_mac[6];
    const esp_err_t error = esp_efuse_mac_get_default(factory_mac);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Unable to read factory MAC: %s", esp_err_to_name(error));
        return error;
    }
    if (!bridge_identity_from_mac(factory_mac, &bridge_identity)) {
        ESP_LOGE(TAG, "Unable to derive Bridge identity");
        return ESP_FAIL;
    }

    identity_available = true;
    ESP_LOGI(TAG, "Bridge identity id=%s hostname=%s.local", bridge_identity.id,
             bridge_identity.hostname);
    return ESP_OK;
}

esp_err_t bridge_discovery_start(void)
{
    if (!identity_available) {
        ESP_LOGE(TAG, "mDNS unavailable because Bridge identity is unavailable");
        return ESP_ERR_INVALID_STATE;
    }
    if (mdns_started) {
        return ESP_OK;
    }

    esp_err_t error = mdns_init();
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Unable to initialize mDNS: %s", esp_err_to_name(error));
        return error;
    }

    char instance_name[sizeof("APEXpulse Bridge ") + BRIDGE_ID_LENGTH];
    snprintf(instance_name, sizeof(instance_name), "APEXpulse Bridge %s",
             bridge_identity.id);
    mdns_txt_item_t metadata[] = {
        {"id", bridge_identity.id},
    };

    error = mdns_hostname_set(bridge_identity.hostname);
    if (error == ESP_OK) {
        error = mdns_instance_name_set(instance_name);
    }
    if (error == ESP_OK) {
        error = mdns_service_add(instance_name, "_apexpulse-bridge", "_tcp",
                                 MODBUS_PROXY_LISTEN_PORT, metadata,
                                 sizeof(metadata) / sizeof(metadata[0]));
    }
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "Unable to configure mDNS: %s", esp_err_to_name(error));
        mdns_free();
        return error;
    }

    mdns_started = true;
    ESP_LOGI(TAG, "mDNS ready hostname=%s.local service=_apexpulse-bridge._tcp "
             "port=%u id=%s",
             bridge_identity.hostname, (unsigned)MODBUS_PROXY_LISTEN_PORT,
             bridge_identity.id);
    return ESP_OK;
}

void bridge_discovery_log_network(bool reconnected,
                                  const esp_ip4_addr_t *address)
{
    if (!identity_available || address == NULL) {
        return;
    }
    ESP_LOGI(TAG, "Bridge network %s id=%s hostname=%s.local ipv4=" IPSTR,
             reconnected ? "reconnected" : "connected", bridge_identity.id,
             bridge_identity.hostname, IP2STR(address));
}
