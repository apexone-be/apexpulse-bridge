#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*proxy_client_admission_lock_fn)(void *context);
typedef void (*proxy_client_admission_unlock_fn)(void *context);

typedef struct {
    uint32_t active;
    uint32_t peak;
    uint32_t rejected;
} proxy_client_admission_stats_t;

typedef struct {
    uint32_t limit;
    proxy_client_admission_stats_t stats;
    void *lock_context;
    proxy_client_admission_lock_fn lock;
    proxy_client_admission_unlock_fn unlock;
} proxy_client_admission_t;

void proxy_client_admission_init(proxy_client_admission_t *admission,
                                 uint32_t limit);
bool proxy_client_admission_try_acquire(proxy_client_admission_t *admission);
bool proxy_client_admission_release(proxy_client_admission_t *admission);
bool proxy_client_admission_snapshot(proxy_client_admission_t *admission,
                                     proxy_client_admission_stats_t *stats);

#ifdef __cplusplus
}
#endif
