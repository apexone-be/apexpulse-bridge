#include "bridge_identity.h"

#include <stddef.h>
#include <string.h>

bool bridge_identity_from_mac(const uint8_t mac[6], bridge_identity_t *identity)
{
    static const char hexadecimal[] = "0123456789abcdef";

    if (mac == NULL || identity == NULL) {
        return false;
    }

    for (size_t index = 0; index < 6; ++index) {
        identity->id[index * 2] = hexadecimal[mac[index] >> 4];
        identity->id[index * 2 + 1] = hexadecimal[mac[index] & 0x0f];
    }
    identity->id[BRIDGE_ID_LENGTH] = '\0';

    memcpy(identity->hostname, BRIDGE_HOSTNAME_PREFIX,
           sizeof(BRIDGE_HOSTNAME_PREFIX) - 1);
    memcpy(identity->hostname + sizeof(BRIDGE_HOSTNAME_PREFIX) - 1,
           identity->id, sizeof(identity->id));
    return true;
}
