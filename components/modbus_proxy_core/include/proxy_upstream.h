#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "modbus_tcp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*proxy_upstream_lock_fn)(void *context);
typedef void (*proxy_upstream_unlock_fn)(void *context);
typedef int (*proxy_upstream_connect_fn)(void *context);
typedef void (*proxy_upstream_close_fn)(void *context, int socket_fd);
typedef int64_t (*proxy_upstream_now_ms_fn)(void *context);
typedef void (*proxy_upstream_state_fn)(void *context, bool connected);
typedef modbus_tcp_io_result_t (*proxy_upstream_send_fn)(
    void *context, int socket_fd, const void *buffer, size_t length, size_t *sent);
typedef modbus_tcp_io_result_t (*proxy_upstream_receive_fn)(
    void *context, int socket_fd, uint8_t *adu, size_t capacity, size_t *adu_length);

typedef enum {
    PROXY_UPSTREAM_OK = 0,
    PROXY_UPSTREAM_LOCK_FAILED,
    PROXY_UPSTREAM_CONNECT_FAILED,
    PROXY_UPSTREAM_SEND_FAILED,
    PROXY_UPSTREAM_RECEIVE_FAILED,
} proxy_upstream_result_t;

typedef struct {
    int64_t queue_wait_ms;
    int64_t upstream_response_ms;
    int64_t transaction_ms;
    size_t request_bytes_sent;
} proxy_upstream_metrics_t;

typedef struct {
    int socket_fd;
    void *lock_context;
    proxy_upstream_lock_fn lock;
    proxy_upstream_unlock_fn unlock;
    void *connection_context;
    proxy_upstream_connect_fn connect;
    proxy_upstream_close_fn close;
    void *clock_context;
    proxy_upstream_now_ms_fn now_ms;
    void *state_context;
    proxy_upstream_state_fn state_changed;
    void *io_context;
    proxy_upstream_send_fn send_request;
    proxy_upstream_receive_fn receive_response;
} proxy_upstream_t;

void proxy_upstream_init(proxy_upstream_t *upstream);
void proxy_upstream_disconnect(proxy_upstream_t *upstream);
proxy_upstream_result_t proxy_upstream_transact(
    proxy_upstream_t *upstream, const uint8_t *request, size_t request_length,
    uint8_t *response, size_t response_capacity, size_t *response_length,
    proxy_upstream_metrics_t *metrics);

#ifdef __cplusplus
}
#endif
