#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BRIDGE_ID_LENGTH 12
#define BRIDGE_HOSTNAME_PREFIX "axpbridge-"
#define BRIDGE_HOSTNAME_LENGTH (sizeof(BRIDGE_HOSTNAME_PREFIX) - 1 + BRIDGE_ID_LENGTH)

typedef struct {
    char id[BRIDGE_ID_LENGTH + 1];
    char hostname[BRIDGE_HOSTNAME_LENGTH + 1];
} bridge_identity_t;

bool bridge_identity_from_mac(const uint8_t mac[6], bridge_identity_t *identity);

#ifdef __cplusplus
}
#endif
