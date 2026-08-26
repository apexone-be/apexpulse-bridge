#include "modbus_tcp.h"
#include "proxy_session.h"
#include "proxy_upstream.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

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
    atomic_int holders;
    atomic_int maximum_holders;
} test_lock_t;

typedef struct {
    uint16_t port;
    atomic_int attempt_count;
    atomic_int connection_count;
} connector_t;

typedef struct {
    int listener;
    int request_count;
    int delay_ms;
    atomic_bool pipelined;
    atomic_int accepted;
    uint16_t transaction_ids[16];
} echo_server_t;

typedef struct {
    int socket_fd;
    proxy_upstream_t *upstream;
    proxy_session_result_t result;
} session_thread_t;

static int64_t monotonic_ms(void *context)
{
    (void)context;
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

static void delay_ms(int milliseconds)
{
    struct timespec delay = {
        .tv_sec = milliseconds / 1000,
        .tv_nsec = (long)(milliseconds % 1000) * 1000000L,
    };
    while (nanosleep(&delay, &delay) < 0 && errno == EINTR) {
    }
}

static int lock_upstream(void *context)
{
    test_lock_t *lock = context;
    if (pthread_mutex_lock(&lock->mutex) != 0) {
        return -1;
    }
    const int holders = atomic_fetch_add(&lock->holders, 1) + 1;
    int maximum = atomic_load(&lock->maximum_holders);
    while (holders > maximum &&
           !atomic_compare_exchange_weak(&lock->maximum_holders, &maximum,
                                         holders)) {
    }
    return 0;
}

static void unlock_upstream(void *context)
{
    test_lock_t *lock = context;
    atomic_fetch_sub(&lock->holders, 1);
    pthread_mutex_unlock(&lock->mutex);
}

static int connect_loopback(void *context)
{
    connector_t *connector = context;
    atomic_fetch_add(&connector->attempt_count, 1);
    const int socket_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket_fd < 0) {
        return -1;
    }

    const struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = htons(connector->port),
        .sin_addr.s_addr = htonl(0x7f000001UL),
    };
    if (connect(socket_fd, (const struct sockaddr *)&address, sizeof(address)) < 0) {
        close(socket_fd);
        return -1;
    }
    atomic_fetch_add(&connector->connection_count, 1);
    return socket_fd;
}

static int create_listener(uint16_t *port)
{
    const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener < 0) {
        return -1;
    }
    const int reuse = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = 0,
        .sin_addr.s_addr = htonl(0x7f000001UL),
    };
    if (bind(listener, (const struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(listener, 8) < 0) {
        close(listener);
        return -1;
    }
    socklen_t address_length = sizeof(address);
    if (getsockname(listener, (struct sockaddr *)&address, &address_length) < 0) {
        close(listener);
        return -1;
    }
    *port = ntohs(address.sin_port);
    return listener;
}

static int reserve_unlistened_port(uint16_t *port)
{
    const int socket_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket_fd < 0) {
        return -1;
    }
    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = 0,
        .sin_addr.s_addr = htonl(0x7f000001UL),
    };
    if (bind(socket_fd, (const struct sockaddr *)&address, sizeof(address)) < 0) {
        close(socket_fd);
        return -1;
    }
    socklen_t address_length = sizeof(address);
    if (getsockname(socket_fd, (struct sockaddr *)&address, &address_length) < 0) {
        close(socket_fd);
        return -1;
    }
    *port = ntohs(address.sin_port);
    return socket_fd;
}

static void initialize_upstream(proxy_upstream_t *upstream, test_lock_t *lock,
                                connector_t *connector)
{
    proxy_upstream_init(upstream);
    pthread_mutex_init(&lock->mutex, NULL);
    atomic_init(&lock->holders, 0);
    atomic_init(&lock->maximum_holders, 0);
    upstream->lock_context = lock;
    upstream->lock = lock_upstream;
    upstream->unlock = unlock_upstream;
    upstream->connection_context = connector;
    upstream->connect = connect_loopback;
    upstream->now_ms = monotonic_ms;
}

static size_t make_request(uint16_t transaction_id, uint8_t *request)
{
    const uint8_t template[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03, 0x00, 0x10, 0x00, 0x02,
    };
    memcpy(request, template, sizeof(template));
    request[0] = (uint8_t)(transaction_id >> 8);
    request[1] = (uint8_t)transaction_id;
    return sizeof(template);
}

static void *echo_server_main(void *argument)
{
    echo_server_t *server = argument;
    const int client = accept(server->listener, NULL, NULL);
    if (client < 0) {
        return NULL;
    }
    atomic_fetch_add(&server->accepted, 1);

    for (int index = 0; index < server->request_count; ++index) {
        uint8_t request[MODBUS_TCP_MAX_ADU_SIZE];
        size_t request_length = 0;
        if (modbus_tcp_receive_adu(client, request, sizeof(request), &request_length) !=
            MODBUS_TCP_IO_OK) {
            break;
        }
        server->transaction_ids[index] =
            (uint16_t)(((uint16_t)request[0] << 8) | request[1]);
        delay_ms(server->delay_ms);

        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(client, &readable);
        struct timeval no_wait = {0};
        if (select(client + 1, &readable, NULL, NULL, &no_wait) > 0) {
            atomic_store(&server->pipelined, true);
        }
        if (modbus_tcp_send_all(client, request, request_length, NULL) !=
            MODBUS_TCP_IO_OK) {
            break;
        }
    }
    close(client);
    close(server->listener);
    return NULL;
}

static void *session_main(void *argument)
{
    session_thread_t *session = argument;
    session->result =
        proxy_run_client_session(session->socket_fd, session->upstream, NULL, NULL);
    close(session->socket_fd);
    return NULL;
}

static bool test_concurrent_downstream_clients(void)
{
    enum { CLIENT_COUNT = 6 };
    uint16_t port = 0;
    echo_server_t server = {
        .listener = create_listener(&port),
        .request_count = CLIENT_COUNT,
        .delay_ms = 20,
    };
    CHECK(server.listener >= 0);
    atomic_init(&server.pipelined, false);
    atomic_init(&server.accepted, 0);

    pthread_t server_thread;
    CHECK(pthread_create(&server_thread, NULL, echo_server_main, &server) == 0);

    connector_t connector = {.port = port};
    atomic_init(&connector.attempt_count, 0);
    atomic_init(&connector.connection_count, 0);
    test_lock_t lock;
    proxy_upstream_t upstream;
    initialize_upstream(&upstream, &lock, &connector);

    int clients[CLIENT_COUNT];
    session_thread_t sessions[CLIENT_COUNT];
    pthread_t session_threads[CLIENT_COUNT];
    for (int index = 0; index < CLIENT_COUNT; ++index) {
        int pair[2];
        CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        clients[index] = pair[0];
        sessions[index] = (session_thread_t){
            .socket_fd = pair[1],
            .upstream = &upstream,
        };
        CHECK(pthread_create(&session_threads[index], NULL, session_main,
                             &sessions[index]) == 0);
    }

    for (int index = 0; index < CLIENT_COUNT; ++index) {
        uint8_t request[16];
        const size_t length = make_request((uint16_t)(0x1000 + index), request);
        CHECK(modbus_tcp_send_all(clients[index], request, length, NULL) ==
              MODBUS_TCP_IO_OK);
    }

    for (int index = 0; index < CLIENT_COUNT; ++index) {
        uint8_t response[MODBUS_TCP_MAX_ADU_SIZE];
        size_t response_length = 0;
        CHECK(modbus_tcp_receive_adu(clients[index], response, sizeof(response),
                                     &response_length) == MODBUS_TCP_IO_OK);
        CHECK(response_length == 12);
        const uint16_t transaction_id =
            (uint16_t)(((uint16_t)response[0] << 8) | response[1]);
        CHECK(transaction_id == (uint16_t)(0x1000 + index));
        close(clients[index]);
    }

    for (int index = 0; index < CLIENT_COUNT; ++index) {
        pthread_join(session_threads[index], NULL);
        CHECK(sessions[index].result == PROXY_SESSION_CLIENT_EOF);
    }
    pthread_join(server_thread, NULL);

    CHECK(atomic_load(&connector.connection_count) == 1);
    CHECK(atomic_load(&connector.attempt_count) == 1);
    CHECK(atomic_load(&lock.maximum_holders) == 1);
    CHECK(!atomic_load(&server.pipelined));
    proxy_upstream_disconnect(&upstream);
    pthread_mutex_destroy(&lock.mutex);
    return true;
}

typedef struct {
    int listener;
    atomic_int phase;
    uint16_t second_connection_transaction;
} stale_server_t;

static void *stale_server_main(void *argument)
{
    stale_server_t *server = argument;
    uint8_t adu[MODBUS_TCP_MAX_ADU_SIZE];
    size_t length = 0;

    int client = accept(server->listener, NULL, NULL);
    if (client < 0) {
        return NULL;
    }
    if (modbus_tcp_receive_adu(client, adu, sizeof(adu), &length) == MODBUS_TCP_IO_OK) {
        modbus_tcp_send_all(client, adu, length, NULL);
    }
    const struct linger reset = {.l_onoff = 1, .l_linger = 0};
    setsockopt(client, SOL_SOCKET, SO_LINGER, &reset, sizeof(reset));
    close(client);
    atomic_store(&server->phase, 1);

    client = accept(server->listener, NULL, NULL);
    if (client >= 0 &&
        modbus_tcp_receive_adu(client, adu, sizeof(adu), &length) == MODBUS_TCP_IO_OK) {
        server->second_connection_transaction =
            (uint16_t)(((uint16_t)adu[0] << 8) | adu[1]);
        modbus_tcp_send_all(client, adu, length, NULL);
    }
    if (client >= 0) {
        close(client);
    }
    close(server->listener);
    atomic_store(&server->phase, 2);
    return NULL;
}

static bool transact(proxy_upstream_t *upstream, uint16_t transaction_id,
                     proxy_upstream_result_t *result)
{
    uint8_t request[16];
    uint8_t response[MODBUS_TCP_MAX_ADU_SIZE];
    size_t response_length = 0;
    const size_t request_length = make_request(transaction_id, request);
    *result = proxy_upstream_transact(upstream, request, request_length, response,
                                      sizeof(response), &response_length, NULL);
    if (*result != PROXY_UPSTREAM_OK) {
        return true;
    }
    return response_length == request_length &&
           memcmp(request, response, request_length) == 0;
}

static bool test_stale_disconnect_no_replay_then_reconnect(void)
{
    uint16_t port = 0;
    stale_server_t server = {.listener = create_listener(&port)};
    CHECK(server.listener >= 0);
    atomic_init(&server.phase, 0);
    pthread_t server_thread;
    CHECK(pthread_create(&server_thread, NULL, stale_server_main, &server) == 0);

    connector_t connector = {.port = port};
    atomic_init(&connector.attempt_count, 0);
    atomic_init(&connector.connection_count, 0);
    test_lock_t lock;
    proxy_upstream_t upstream;
    initialize_upstream(&upstream, &lock, &connector);

    proxy_upstream_result_t result;
    CHECK(transact(&upstream, 0x2001, &result));
    CHECK(result == PROXY_UPSTREAM_OK);
    while (atomic_load(&server.phase) < 1) {
        delay_ms(1);
    }
    delay_ms(10);

    CHECK(transact(&upstream, 0x2002, &result));
    CHECK(result == PROXY_UPSTREAM_SEND_FAILED ||
          result == PROXY_UPSTREAM_RECEIVE_FAILED);
    CHECK(atomic_load(&connector.connection_count) == 1);

    CHECK(transact(&upstream, 0x2003, &result));
    CHECK(result == PROXY_UPSTREAM_OK);
    CHECK(atomic_load(&connector.connection_count) == 2);
    pthread_join(server_thread, NULL);
    CHECK(server.second_connection_transaction == 0x2003);

    proxy_upstream_disconnect(&upstream);
    pthread_mutex_destroy(&lock.mutex);
    return true;
}

static bool test_initial_refusal_then_later_recovery(void)
{
    uint16_t refused_port = 0;
    const int reserved_socket = reserve_unlistened_port(&refused_port);
    CHECK(reserved_socket >= 0);
    close(reserved_socket);

    connector_t connector = {.port = refused_port};
    atomic_init(&connector.attempt_count, 0);
    atomic_init(&connector.connection_count, 0);
    test_lock_t lock;
    proxy_upstream_t upstream;
    initialize_upstream(&upstream, &lock, &connector);

    proxy_upstream_result_t result;
    CHECK(transact(&upstream, 0x2501, &result));
    CHECK(result == PROXY_UPSTREAM_CONNECT_FAILED);
    CHECK(atomic_load(&connector.attempt_count) == 1);
    CHECK(atomic_load(&connector.connection_count) == 0);

    uint16_t recovery_port = 0;
    echo_server_t server = {
        .listener = create_listener(&recovery_port),
        .request_count = 1,
    };
    CHECK(server.listener >= 0);
    atomic_init(&server.pipelined, false);
    atomic_init(&server.accepted, 0);
    pthread_t server_thread;
    CHECK(pthread_create(&server_thread, NULL, echo_server_main, &server) == 0);

    connector.port = recovery_port;
    CHECK(transact(&upstream, 0x2502, &result));
    CHECK(result == PROXY_UPSTREAM_OK);
    pthread_join(server_thread, NULL);
    CHECK(atomic_load(&connector.attempt_count) == 2);
    CHECK(atomic_load(&connector.connection_count) == 1);
    CHECK(server.transaction_ids[0] == 0x2502);

    proxy_upstream_disconnect(&upstream);
    pthread_mutex_destroy(&lock.mutex);
    return true;
}

typedef struct {
    int listener;
    atomic_int requests_received;
} fragmented_response_server_t;

static void *fragmented_response_server_main(void *argument)
{
    fragmented_response_server_t *server = argument;
    const int client = accept(server->listener, NULL, NULL);
    if (client >= 0) {
        uint8_t request[MODBUS_TCP_MAX_ADU_SIZE];
        size_t request_length = 0;
        if (modbus_tcp_receive_adu(client, request, sizeof(request),
                                   &request_length) == MODBUS_TCP_IO_OK) {
            atomic_fetch_add(&server->requests_received, 1);
            for (size_t index = 0; index < request_length; ++index) {
                if (send(client, &request[index], 1, 0) != 1) {
                    break;
                }
            }
        }
        close(client);
    }
    close(server->listener);
    return NULL;
}

static bool test_fragmented_upstream_response(void)
{
    uint16_t port = 0;
    fragmented_response_server_t server = {
        .listener = create_listener(&port),
    };
    CHECK(server.listener >= 0);
    atomic_init(&server.requests_received, 0);
    pthread_t server_thread;
    CHECK(pthread_create(&server_thread, NULL, fragmented_response_server_main,
                         &server) == 0);

    connector_t connector = {.port = port};
    atomic_init(&connector.attempt_count, 0);
    atomic_init(&connector.connection_count, 0);
    test_lock_t lock;
    proxy_upstream_t upstream;
    initialize_upstream(&upstream, &lock, &connector);

    proxy_upstream_result_t result;
    CHECK(transact(&upstream, 0x2601, &result));
    CHECK(result == PROXY_UPSTREAM_OK);
    pthread_join(server_thread, NULL);
    CHECK(atomic_load(&server.requests_received) == 1);

    proxy_upstream_disconnect(&upstream);
    pthread_mutex_destroy(&lock.mutex);
    return true;
}

static bool test_malformed_and_truncated_downstream_traffic(void)
{
    connector_t connector = {0};
    atomic_init(&connector.attempt_count, 0);
    atomic_init(&connector.connection_count, 0);
    test_lock_t lock;
    proxy_upstream_t upstream;
    initialize_upstream(&upstream, &lock, &connector);

    int pair[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    session_thread_t truncated = {
        .socket_fd = pair[1],
        .upstream = &upstream,
    };
    pthread_t thread;
    CHECK(pthread_create(&thread, NULL, session_main, &truncated) == 0);
    const uint8_t partial_header[] = {0x00, 0x01, 0x00};
    CHECK(modbus_tcp_send_all(pair[0], partial_header, sizeof(partial_header),
                              NULL) == MODBUS_TCP_IO_OK);
    close(pair[0]);
    pthread_join(thread, NULL);
    CHECK(truncated.result == PROXY_SESSION_CLIENT_RECEIVE_FAILED);

    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    session_thread_t malformed = {
        .socket_fd = pair[1],
        .upstream = &upstream,
    };
    CHECK(pthread_create(&thread, NULL, session_main, &malformed) == 0);
    const uint8_t invalid_length[] = {0, 1, 0, 0, 0, 1, 1};
    CHECK(modbus_tcp_send_all(pair[0], invalid_length, sizeof(invalid_length),
                              NULL) == MODBUS_TCP_IO_OK);
    pthread_join(thread, NULL);
    close(pair[0]);
    CHECK(malformed.result == PROXY_SESSION_CLIENT_RECEIVE_FAILED);
    CHECK(atomic_load(&connector.attempt_count) == 0);

    pthread_mutex_destroy(&lock.mutex);
    return true;
}

static bool test_repeated_and_abrupt_downstream_disconnects(void)
{
    enum { SESSION_COUNT = 200 };
    connector_t connector = {0};
    atomic_init(&connector.attempt_count, 0);
    atomic_init(&connector.connection_count, 0);
    test_lock_t lock;
    proxy_upstream_t upstream;
    initialize_upstream(&upstream, &lock, &connector);

    for (int index = 0; index < SESSION_COUNT; ++index) {
        int pair[2];
        CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        session_thread_t session = {
            .socket_fd = pair[1],
            .upstream = &upstream,
        };
        pthread_t thread;
        CHECK(pthread_create(&thread, NULL, session_main, &session) == 0);
        close(pair[0]);
        pthread_join(thread, NULL);
        CHECK(session.result == PROXY_SESSION_CLIENT_EOF);
    }
    CHECK(atomic_load(&connector.attempt_count) == 0);

    pthread_mutex_destroy(&lock.mutex);
    return true;
}

typedef struct {
    int listener;
    atomic_int requests_received;
} partial_response_server_t;

static void *partial_response_server_main(void *argument)
{
    partial_response_server_t *server = argument;
    const int client = accept(server->listener, NULL, NULL);
    if (client >= 0) {
        uint8_t request[MODBUS_TCP_MAX_ADU_SIZE];
        size_t length = 0;
        if (modbus_tcp_receive_adu(client, request, sizeof(request), &length) ==
            MODBUS_TCP_IO_OK) {
            atomic_fetch_add(&server->requests_received, 1);
            modbus_tcp_send_all(client, request, 9, NULL);
        }
        close(client);
    }
    close(server->listener);
    return NULL;
}

static bool test_disconnect_while_receiving_no_replay(void)
{
    uint16_t port = 0;
    partial_response_server_t server = {.listener = create_listener(&port)};
    CHECK(server.listener >= 0);
    atomic_init(&server.requests_received, 0);
    pthread_t server_thread;
    CHECK(pthread_create(&server_thread, NULL, partial_response_server_main,
                         &server) == 0);

    connector_t connector = {.port = port};
    atomic_init(&connector.attempt_count, 0);
    atomic_init(&connector.connection_count, 0);
    test_lock_t lock;
    proxy_upstream_t upstream;
    initialize_upstream(&upstream, &lock, &connector);

    proxy_upstream_result_t result;
    CHECK(transact(&upstream, 0x3001, &result));
    CHECK(result == PROXY_UPSTREAM_RECEIVE_FAILED);
    CHECK(atomic_load(&connector.connection_count) == 1);
    pthread_join(server_thread, NULL);
    CHECK(atomic_load(&server.requests_received) == 1);

    pthread_mutex_destroy(&lock.mutex);
    return true;
}

typedef struct {
    int peer_socket;
    atomic_int connects;
    atomic_int send_attempts;
} send_failure_t;

static int connect_socketpair(void *context)
{
    send_failure_t *failure = context;
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) < 0) {
        return -1;
    }
    failure->peer_socket = pair[1];
    atomic_fetch_add(&failure->connects, 1);
    return pair[0];
}

static modbus_tcp_io_result_t fail_during_send(void *context, int socket_fd,
                                               const void *buffer, size_t length,
                                               size_t *sent)
{
    (void)socket_fd;
    (void)buffer;
    (void)length;
    send_failure_t *failure = context;
    atomic_fetch_add(&failure->send_attempts, 1);
    *sent = 4;
    errno = EPIPE;
    return MODBUS_TCP_IO_ERROR;
}

static bool test_disconnect_while_sending_no_replay(void)
{
    send_failure_t failure = {.peer_socket = -1};
    atomic_init(&failure.connects, 0);
    atomic_init(&failure.send_attempts, 0);
    test_lock_t lock;
    proxy_upstream_t upstream;
    proxy_upstream_init(&upstream);
    pthread_mutex_init(&lock.mutex, NULL);
    atomic_init(&lock.holders, 0);
    atomic_init(&lock.maximum_holders, 0);
    upstream.lock_context = &lock;
    upstream.lock = lock_upstream;
    upstream.unlock = unlock_upstream;
    upstream.connection_context = &failure;
    upstream.connect = connect_socketpair;
    upstream.io_context = &failure;
    upstream.send_request = fail_during_send;
    upstream.now_ms = monotonic_ms;

    uint8_t request[16];
    uint8_t response[MODBUS_TCP_MAX_ADU_SIZE];
    size_t response_length = 0;
    proxy_upstream_metrics_t metrics;
    const size_t request_length = make_request(0x4001, request);
    CHECK(proxy_upstream_transact(&upstream, request, request_length, response,
                                  sizeof(response), &response_length, &metrics) ==
          PROXY_UPSTREAM_SEND_FAILED);
    CHECK(metrics.request_bytes_sent == 4);
    CHECK(atomic_load(&failure.connects) == 1);
    CHECK(atomic_load(&failure.send_attempts) == 1);

    close(failure.peer_socket);
    pthread_mutex_destroy(&lock.mutex);
    return true;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    const struct {
        const char *name;
        bool (*function)(void);
    } tests[] = {
        {"concurrent downstream clients are serialized and routed",
         test_concurrent_downstream_clients},
        {"stale disconnect is not replayed and next transaction reconnects",
         test_stale_disconnect_no_replay_then_reconnect},
        {"initial refusal fails and a later transaction recovers",
         test_initial_refusal_then_later_recovery},
        {"fragmented upstream response is reassembled",
         test_fragmented_upstream_response},
        {"malformed and truncated downstream traffic is rejected",
         test_malformed_and_truncated_downstream_traffic},
        {"repeated and abrupt downstream disconnects close cleanly",
         test_repeated_and_abrupt_downstream_disconnects},
        {"disconnect while receiving is not replayed",
         test_disconnect_while_receiving_no_replay},
        {"disconnect while sending is not replayed",
         test_disconnect_while_sending_no_replay},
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
