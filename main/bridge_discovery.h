#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "esp_netif_ip_addr.h"

esp_err_t bridge_discovery_initialize(void);
esp_err_t bridge_discovery_start(void);
void bridge_discovery_log_network(bool reconnected,
                                  const esp_ip4_addr_t *address);
