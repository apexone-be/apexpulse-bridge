#include "proxy_session.h"

static int64_t now_ms(proxy_upstream_t *upstream)
{
    return upstream->now_ms == NULL ? 0 : upstream->now_ms(upstream->clock_context);
}

proxy_session_result_t proxy_run_client_session(int client_socket,
                                                proxy_upstream_t *upstream,
                                                proxy_session_event_fn event_fn,
                                                void *event_context)
{
    uint8_t request[MODBUS_TCP_MAX_ADU_SIZE];
    uint8_t response[MODBUS_TCP_MAX_ADU_SIZE];

    for (;;) {
        size_t request_length = 0;
        const modbus_tcp_io_result_t receive_result = modbus_tcp_receive_adu(
            client_socket, request, sizeof(request), &request_length);
        if (receive_result == MODBUS_TCP_IO_EOF) {
            return PROXY_SESSION_CLIENT_EOF;
        }
        if (receive_result != MODBUS_TCP_IO_OK) {
            return PROXY_SESSION_CLIENT_RECEIVE_FAILED;
        }

        proxy_session_event_t event = {0};
        if (modbus_tcp_parse_adu(request, request_length, &event.request) !=
            MODBUS_TCP_IO_OK) {
            return PROXY_SESSION_CLIENT_RECEIVE_FAILED;
        }

        const int64_t started_at = now_ms(upstream);
        event.upstream_result = proxy_upstream_transact(
            upstream, request, request_length, response, sizeof(response),
            &event.response_length, &event.upstream_metrics);
        if (event.upstream_result != PROXY_UPSTREAM_OK) {
            event.total_request_ms = now_ms(upstream) - started_at;
            if (event_fn != NULL) {
                event_fn(event_context, &event);
            }
            return PROXY_SESSION_UPSTREAM_FAILED;
        }

        if (modbus_tcp_send_all(client_socket, response, event.response_length, NULL) !=
            MODBUS_TCP_IO_OK) {
            event.total_request_ms = now_ms(upstream) - started_at;
            if (event_fn != NULL) {
                event_fn(event_context, &event);
            }
            return PROXY_SESSION_CLIENT_SEND_FAILED;
        }

        event.total_request_ms = now_ms(upstream) - started_at;
        if (event_fn != NULL) {
            event_fn(event_context, &event);
        }
    }
}
