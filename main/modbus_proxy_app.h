#pragma once

#include "esp_err.h"

#define MODBUS_PROXY_LISTEN_PORT 502

esp_err_t modbus_proxy_start(void);
