#include "proxy_upstream.h"

#include <string.h>
#include <unistd.h>

static int64_t now_ms(proxy_upstream_t *upstream)
{
    return upstream->now_ms == NULL ? 0 : upstream->now_ms(upstream->clock_context);
}

static modbus_tcp_io_result_t send_request(proxy_upstream_t *upstream,
                                           const void *buffer, size_t length,
                                           size_t *sent)
{
    if (upstream->send_request != NULL) {
        return upstream->send_request(upstream->io_context, upstream->socket_fd,
                                      buffer, length, sent);
    }
    return modbus_tcp_send_all(upstream->socket_fd, buffer, length, sent);
}

static modbus_tcp_io_result_t receive_response(proxy_upstream_t *upstream,
                                               uint8_t *response, size_t capacity,
                                               size_t *response_length)
{
    if (upstream->receive_response != NULL) {
        return upstream->receive_response(upstream->io_context, upstream->socket_fd,
                                          response, capacity, response_length);
    }
    return modbus_tcp_receive_adu(upstream->socket_fd, response, capacity,
                                  response_length);
}

static void close_connection(proxy_upstream_t *upstream)
{
    if (upstream->socket_fd < 0) {
        return;
    }

    if (upstream->close != NULL) {
        upstream->close(upstream->connection_context, upstream->socket_fd);
    } else {
        close(upstream->socket_fd);
    }
    upstream->socket_fd = -1;
    if (upstream->state_changed != NULL) {
        upstream->state_changed(upstream->state_context, false);
    }
}

void proxy_upstream_init(proxy_upstream_t *upstream)
{
    memset(upstream, 0, sizeof(*upstream));
    upstream->socket_fd = -1;
}

void proxy_upstream_disconnect(proxy_upstream_t *upstream)
{
    close_connection(upstream);
}

proxy_upstream_result_t proxy_upstream_transact(
    proxy_upstream_t *upstream, const uint8_t *request, size_t request_length,
    uint8_t *response, size_t response_capacity, size_t *response_length,
    proxy_upstream_metrics_t *metrics)
{
    proxy_upstream_metrics_t local_metrics = {0};
    proxy_upstream_result_t result = PROXY_UPSTREAM_OK;
    const int64_t queued_at = now_ms(upstream);

    if (upstream->lock == NULL || upstream->unlock == NULL ||
        upstream->connect == NULL || upstream->lock(upstream->lock_context) != 0) {
        return PROXY_UPSTREAM_LOCK_FAILED;
    }

    const int64_t locked_at = now_ms(upstream);
    local_metrics.queue_wait_ms = locked_at - queued_at;

    if (upstream->socket_fd < 0) {
        upstream->socket_fd = upstream->connect(upstream->connection_context);
        if (upstream->socket_fd < 0) {
            result = PROXY_UPSTREAM_CONNECT_FAILED;
            goto done;
        }
        if (upstream->state_changed != NULL) {
            upstream->state_changed(upstream->state_context, true);
        }
    }

    size_t sent = 0;
    if (send_request(upstream, request, request_length, &sent) != MODBUS_TCP_IO_OK) {
        local_metrics.request_bytes_sent = sent;
        close_connection(upstream);
        result = PROXY_UPSTREAM_SEND_FAILED;
        goto done;
    }
    local_metrics.request_bytes_sent = sent;

    const int64_t request_sent_at = now_ms(upstream);
    const modbus_tcp_io_result_t receive_result =
        receive_response(upstream, response, response_capacity, response_length);
    local_metrics.upstream_response_ms = now_ms(upstream) - request_sent_at;
    if (receive_result != MODBUS_TCP_IO_OK) {
        close_connection(upstream);
        result = PROXY_UPSTREAM_RECEIVE_FAILED;
        goto done;
    }

done:
    local_metrics.transaction_ms = now_ms(upstream) - locked_at;
    upstream->unlock(upstream->lock_context);
    if (metrics != NULL) {
        *metrics = local_metrics;
    }
    return result;
}
