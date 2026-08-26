#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "proxy_client_admission.h"

typedef enum {
    BRIDGE_DIAGNOSTIC_WIFI_DISCONNECT = 0,
    BRIDGE_DIAGNOSTIC_WIFI_RECONNECT,
    BRIDGE_DIAGNOSTIC_DOWNSTREAM_CONNECT,
    BRIDGE_DIAGNOSTIC_DOWNSTREAM_DISCONNECT,
    BRIDGE_DIAGNOSTIC_ACCEPT_FAILURE,
    BRIDGE_DIAGNOSTIC_ACCEPT_SOCKET_EXHAUSTION,
    BRIDGE_DIAGNOSTIC_UPSTREAM_CONNECT_ATTEMPT,
    BRIDGE_DIAGNOSTIC_UPSTREAM_CONNECT,
    BRIDGE_DIAGNOSTIC_UPSTREAM_FAILURE,
    BRIDGE_DIAGNOSTIC_UPSTREAM_ERROR,
    BRIDGE_DIAGNOSTIC_TRANSACTION_SUCCESS,
    BRIDGE_DIAGNOSTIC_COUNTER_COUNT,
} bridge_diagnostic_counter_t;

esp_err_t bridge_diagnostics_start(void);
void bridge_diagnostics_increment(bridge_diagnostic_counter_t counter);
void bridge_diagnostics_set_client_admission(
    proxy_client_admission_t *admission);
void bridge_diagnostics_set_upstream_connected(bool connected);
void bridge_diagnostics_note_request(void);
void bridge_diagnostics_note_transaction_success(void);
