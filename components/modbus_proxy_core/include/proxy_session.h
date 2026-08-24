#pragma once

#include <stddef.h>
#include <stdint.h>

#include "modbus_tcp.h"
#include "proxy_upstream.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PROXY_SESSION_CLIENT_EOF = 0,
    PROXY_SESSION_CLIENT_RECEIVE_FAILED,
    PROXY_SESSION_UPSTREAM_FAILED,
    PROXY_SESSION_CLIENT_SEND_FAILED,
} proxy_session_result_t;

typedef struct {
    modbus_tcp_adu_info_t request;
    size_t response_length;
    proxy_upstream_result_t upstream_result;
    proxy_upstream_metrics_t upstream_metrics;
    int64_t total_request_ms;
} proxy_session_event_t;

typedef void (*proxy_session_event_fn)(void *context,
                                       const proxy_session_event_t *event);

proxy_session_result_t proxy_run_client_session(int client_socket,
                                                proxy_upstream_t *upstream,
                                                proxy_session_event_fn event_fn,
                                                void *event_context);

#ifdef __cplusplus
}
#endif
