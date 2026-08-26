#include "proxy_client_admission.h"

#include <string.h>

static bool lock_admission(proxy_client_admission_t *admission)
{
    return admission != NULL && admission->lock != NULL &&
           admission->unlock != NULL &&
           admission->lock(admission->lock_context) == 0;
}

void proxy_client_admission_init(proxy_client_admission_t *admission,
                                 uint32_t limit)
{
    memset(admission, 0, sizeof(*admission));
    admission->limit = limit;
}

bool proxy_client_admission_try_acquire(proxy_client_admission_t *admission)
{
    if (!lock_admission(admission)) {
        return false;
    }

    if (admission->stats.active >= admission->limit) {
        ++admission->stats.rejected;
        admission->unlock(admission->lock_context);
        return false;
    }

    ++admission->stats.active;
    if (admission->stats.active > admission->stats.peak) {
        admission->stats.peak = admission->stats.active;
    }
    admission->unlock(admission->lock_context);
    return true;
}

bool proxy_client_admission_release(proxy_client_admission_t *admission)
{
    if (!lock_admission(admission)) {
        return false;
    }

    if (admission->stats.active == 0) {
        admission->unlock(admission->lock_context);
        return false;
    }
    --admission->stats.active;
    admission->unlock(admission->lock_context);
    return true;
}

bool proxy_client_admission_snapshot(proxy_client_admission_t *admission,
                                     proxy_client_admission_stats_t *stats)
{
    if (stats == NULL || !lock_admission(admission)) {
        return false;
    }
    *stats = admission->stats;
    admission->unlock(admission->lock_context);
    return true;
}
