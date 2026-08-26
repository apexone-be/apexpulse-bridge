#include "proxy_client_admission.h"

#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                      \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__,   \
                    #condition);                                                 \
            return false;                                                        \
        }                                                                       \
    } while (0)

typedef struct {
    pthread_mutex_t mutex;
    proxy_client_admission_t admission;
} fixture_t;

static int lock_admission(void *context)
{
    return pthread_mutex_lock(context);
}

static void unlock_admission(void *context)
{
    pthread_mutex_unlock(context);
}

static void initialize_fixture(fixture_t *fixture)
{
    pthread_mutex_init(&fixture->mutex, NULL);
    proxy_client_admission_init(&fixture->admission, 4);
    fixture->admission.lock_context = &fixture->mutex;
    fixture->admission.lock = lock_admission;
    fixture->admission.unlock = unlock_admission;
}

static void destroy_fixture(fixture_t *fixture)
{
    pthread_mutex_destroy(&fixture->mutex);
}

static bool test_four_client_limit_and_accounting(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    for (int index = 0; index < 4; ++index) {
        CHECK(proxy_client_admission_try_acquire(&fixture.admission));
    }
    CHECK(!proxy_client_admission_try_acquire(&fixture.admission));

    proxy_client_admission_stats_t stats;
    CHECK(proxy_client_admission_snapshot(&fixture.admission, &stats));
    CHECK(stats.active == 4 && stats.peak == 4 && stats.rejected == 1);
    destroy_fixture(&fixture);
    return true;
}

static bool test_rejection_does_not_leak_capacity(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    for (int index = 0; index < 4; ++index) {
        CHECK(proxy_client_admission_try_acquire(&fixture.admission));
    }
    for (int index = 0; index < 5; ++index) {
        CHECK(!proxy_client_admission_try_acquire(&fixture.admission));
    }
    CHECK(proxy_client_admission_release(&fixture.admission));
    CHECK(proxy_client_admission_try_acquire(&fixture.admission));

    proxy_client_admission_stats_t stats;
    CHECK(proxy_client_admission_snapshot(&fixture.admission, &stats));
    CHECK(stats.active == 4 && stats.peak == 4 && stats.rejected == 5);
    destroy_fixture(&fixture);
    return true;
}

static bool test_disconnects_restore_all_capacity(void)
{
    fixture_t fixture;
    initialize_fixture(&fixture);
    for (int index = 0; index < 4; ++index) {
        CHECK(proxy_client_admission_try_acquire(&fixture.admission));
    }
    for (int index = 0; index < 4; ++index) {
        CHECK(proxy_client_admission_release(&fixture.admission));
    }

    proxy_client_admission_stats_t stats;
    CHECK(proxy_client_admission_snapshot(&fixture.admission, &stats));
    CHECK(stats.active == 0 && stats.peak == 4 && stats.rejected == 0);
    CHECK(!proxy_client_admission_release(&fixture.admission));
    destroy_fixture(&fixture);
    return true;
}

typedef struct {
    proxy_client_admission_t *admission;
    uint32_t attempts;
    uint32_t acquired;
    uint32_t rejected;
} worker_t;

static void *worker_main(void *argument)
{
    worker_t *worker = argument;
    for (uint32_t attempt = 0; attempt < worker->attempts; ++attempt) {
        if (proxy_client_admission_try_acquire(worker->admission)) {
            ++worker->acquired;
            sched_yield();
            proxy_client_admission_release(worker->admission);
        } else {
            ++worker->rejected;
        }
    }
    return NULL;
}

static bool test_concurrent_connect_disconnect_accounting(void)
{
    enum { WORKER_COUNT = 8, ATTEMPTS = 1000 };
    fixture_t fixture;
    initialize_fixture(&fixture);
    worker_t workers[WORKER_COUNT];
    pthread_t threads[WORKER_COUNT];
    for (size_t index = 0; index < WORKER_COUNT; ++index) {
        workers[index] = (worker_t){
            .admission = &fixture.admission,
            .attempts = ATTEMPTS,
        };
        CHECK(pthread_create(&threads[index], NULL, worker_main, &workers[index]) ==
              0);
    }

    uint32_t acquired = 0;
    uint32_t rejected = 0;
    for (size_t index = 0; index < WORKER_COUNT; ++index) {
        pthread_join(threads[index], NULL);
        acquired += workers[index].acquired;
        rejected += workers[index].rejected;
    }

    proxy_client_admission_stats_t stats;
    CHECK(proxy_client_admission_snapshot(&fixture.admission, &stats));
    CHECK(acquired + rejected == WORKER_COUNT * ATTEMPTS);
    CHECK(stats.active == 0 && stats.peak <= 4);
    CHECK(stats.rejected == rejected);
    destroy_fixture(&fixture);
    return true;
}

int main(void)
{
    const struct {
        const char *name;
        bool (*function)(void);
    } tests[] = {
        {"four-client limit and fifth rejection",
         test_four_client_limit_and_accounting},
        {"rejection does not leak capacity",
         test_rejection_does_not_leak_capacity},
        {"disconnects restore all capacity",
         test_disconnects_restore_all_capacity},
        {"concurrent connect/disconnect accounting",
         test_concurrent_connect_disconnect_accounting},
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
