#include "bridge_identity.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, \
                    #condition);                                                \
            return false;                                                       \
        }                                                                       \
    } while (0)

static bool test_deterministic_identity_and_hostname(void)
{
    const uint8_t mac[] = {0x24, 0x6f, 0x28, 0x01, 0xab, 0xcd};
    bridge_identity_t first;
    bridge_identity_t second;

    CHECK(bridge_identity_from_mac(mac, &first));
    CHECK(bridge_identity_from_mac(mac, &second));
    CHECK(strcmp(first.id, "246f2801abcd") == 0);
    CHECK(strcmp(first.hostname, "axpbridge-246f2801abcd") == 0);
    CHECK(strcmp(first.id, second.id) == 0);
    CHECK(strcmp(first.hostname, second.hostname) == 0);
    return true;
}

static bool test_full_mac_affects_identity(void)
{
    const uint8_t first_mac[] = {0x24, 0x6f, 0x28, 0x01, 0xab, 0xcd};
    const uint8_t second_mac[] = {0x25, 0x6f, 0x28, 0x01, 0xab, 0xcd};
    bridge_identity_t first;
    bridge_identity_t second;

    CHECK(bridge_identity_from_mac(first_mac, &first));
    CHECK(bridge_identity_from_mac(second_mac, &second));
    CHECK(strcmp(first.id, second.id) != 0);
    CHECK(strcmp(first.hostname, second.hostname) != 0);
    return true;
}

static bool test_invalid_arguments(void)
{
    const uint8_t mac[6] = {0};
    bridge_identity_t identity;

    CHECK(!bridge_identity_from_mac(NULL, &identity));
    CHECK(!bridge_identity_from_mac(mac, NULL));
    return true;
}

int main(void)
{
    const struct {
        const char *name;
        bool (*function)(void);
    } tests[] = {
        {"deterministic identity and hostname",
         test_deterministic_identity_and_hostname},
        {"full MAC affects identity", test_full_mac_affects_identity},
        {"invalid arguments", test_invalid_arguments},
    };

    for (size_t index = 0; index < sizeof(tests) / sizeof(tests[0]); ++index) {
        if (!tests[index].function()) {
            fprintf(stderr, "FAILED: %s\n", tests[index].name);
            return EXIT_FAILURE;
        }
        printf("PASS: %s\n", tests[index].name);
    }
    return EXIT_SUCCESS;
}
