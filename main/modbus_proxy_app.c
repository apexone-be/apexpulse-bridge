#include "modbus_proxy_app.h"

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "config.h"
#include "diagnostics.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "proxy_session.h"
#include "proxy_upstream.h"

#define MODBUS_TCP_PORT 502
#define LISTEN_BACKLOG 8
#define CLIENT_TASK_STACK_SIZE 4096

static const char *TAG = "modbus_proxy";
static proxy_upstream_t marstek_upstream;
static SemaphoreHandle_t marstek_mutex;

typedef struct {
    int socket_fd;
    char peer[INET_ADDRSTRLEN];
    uint16_t port;
} client_context_t;

static int64_t current_time_ms(void *context)
{
    (void)context;
    return esp_timer_get_time() / 1000;
}

static int lock_upstream(void *context)
{
    return xSemaphoreTake((SemaphoreHandle_t)context, portMAX_DELAY) == pdTRUE ? 0
                                                                              : -1;
}

static void unlock_upstream(void *context)
{
    xSemaphoreGive((SemaphoreHandle_t)context);
}

static int connect_upstream(void *context)
{
    (void)context;
    const int socket_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket_fd < 0) {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_FAILURE);
        ESP_LOGE(TAG, "Unable to create upstream socket: errno=%d", errno);
        return -1;
    }

    const struct timeval timeout = {
        .tv_sec = APEXPULSE_UPSTREAM_TIMEOUT_MS / 1000,
        .tv_usec = (APEXPULSE_UPSTREAM_TIMEOUT_MS % 1000) * 1000,
    };
    const int keepalive = 1;
    setsockopt(socket_fd, SOL_SOCKET, SO_KEEPALIVE, &keepalive, sizeof(keepalive));
    setsockopt(socket_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(socket_fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = htons(MODBUS_TCP_PORT),
    };
    if (inet_pton(AF_INET, APEXPULSE_MARSTEK_IPV4, &address.sin_addr) != 1) {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_FAILURE);
        ESP_LOGE(TAG, "Invalid Marstek IPv4 address: %s", APEXPULSE_MARSTEK_IPV4);
        close(socket_fd);
        return -1;
    }

    ESP_LOGI(TAG, "Connecting upstream to %s:%d", APEXPULSE_MARSTEK_IPV4,
             MODBUS_TCP_PORT);
    if (connect(socket_fd, (const struct sockaddr *)&address, sizeof(address)) < 0) {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_FAILURE);
        ESP_LOGW(TAG, "Upstream connection failed: errno=%d", errno);
        close(socket_fd);
        return -1;
    }
    return socket_fd;
}

static void close_upstream(void *context, int socket_fd)
{
    (void)context;
    shutdown(socket_fd, SHUT_RDWR);
    close(socket_fd);
}

static void upstream_state_changed(void *context, bool connected)
{
    (void)context;
    if (connected) {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_CONNECT);
        ESP_LOGI(TAG, "Upstream connected");
    } else {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_FAILURE);
        ESP_LOGW(TAG, "Upstream disconnected after failure");
    }
}

static void log_transaction(void *context, const proxy_session_event_t *event)
{
    const client_context_t *client = context;
    if (event->upstream_result == PROXY_UPSTREAM_OK) {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_TRANSACTION_SUCCESS);
        ESP_LOGI(TAG,
                 "client=%s:%u tx=%u function=0x%02x request=%u response=%u "
                 "wait=%" PRId64 "ms upstream=%" PRId64 "ms total=%" PRId64 "ms",
                 client->peer, (unsigned)client->port,
                 (unsigned)event->request.transaction_id,
                 (unsigned)event->request.function_code,
                 (unsigned)event->request.adu_length,
                 (unsigned)event->response_length,
                 event->upstream_metrics.queue_wait_ms,
                 event->upstream_metrics.upstream_response_ms,
                 event->total_request_ms);
    } else {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_ERROR);
        ESP_LOGW(TAG,
                 "client=%s:%u tx=%u function=0x%02x request=%u response=%u "
                 "upstream_error=%d sent=%u wait=%" PRId64 "ms upstream=%" PRId64
                 "ms total=%" PRId64 "ms",
                 client->peer, (unsigned)client->port,
                 (unsigned)event->request.transaction_id,
                 (unsigned)event->request.function_code,
                 (unsigned)event->request.adu_length,
                 (unsigned)event->response_length,
                 event->upstream_result,
                 (unsigned)event->upstream_metrics.request_bytes_sent,
                 event->upstream_metrics.queue_wait_ms,
                 event->upstream_metrics.upstream_response_ms,
                 event->total_request_ms);
    }
}

static void client_task(void *argument)
{
    client_context_t *client = argument;
    const proxy_session_result_t result = proxy_run_client_session(
        client->socket_fd, &marstek_upstream, log_transaction, client);

    ESP_LOGI(TAG, "Client disconnected: %s:%u reason=%d", client->peer,
             (unsigned)client->port, result);
    bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_DOWNSTREAM_DISCONNECT);
    shutdown(client->socket_fd, SHUT_RDWR);
    close(client->socket_fd);
    free(client);
    vTaskDelete(NULL);
}

static void listener_task(void *argument)
{
    (void)argument;
    const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener < 0) {
        ESP_LOGE(TAG, "Unable to create listener socket: errno=%d", errno);
        vTaskDelete(NULL);
        return;
    }

    const int reuse = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    const struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = htons(MODBUS_TCP_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(listener, (const struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(listener, LISTEN_BACKLOG) < 0) {
        ESP_LOGE(TAG, "Unable to listen on port %d: errno=%d", MODBUS_TCP_PORT,
                 errno);
        close(listener);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "Listening for Modbus TCP clients on port %d", MODBUS_TCP_PORT);

    for (;;) {
        struct sockaddr_in peer_address;
        socklen_t peer_length = sizeof(peer_address);
        const int client_socket =
            accept(listener, (struct sockaddr *)&peer_address, &peer_length);
        if (client_socket < 0) {
            ESP_LOGW(TAG, "Client accept failed: errno=%d", errno);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_DOWNSTREAM_CONNECT);

        client_context_t *client = calloc(1, sizeof(*client));
        if (client == NULL) {
            ESP_LOGE(TAG, "Unable to allocate client context");
            close(client_socket);
            bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_DOWNSTREAM_DISCONNECT);
            continue;
        }
        client->socket_fd = client_socket;
        client->port = ntohs(peer_address.sin_port);
        inet_ntop(AF_INET, &peer_address.sin_addr, client->peer, sizeof(client->peer));
        ESP_LOGI(TAG, "Client connected: %s:%u", client->peer,
                 (unsigned)client->port);

        if (xTaskCreate(client_task, "modbus_client", CLIENT_TASK_STACK_SIZE, client,
                        5, NULL) != pdPASS) {
            ESP_LOGE(TAG, "Unable to create task for client %s:%u", client->peer,
                     (unsigned)client->port);
            close(client_socket);
            free(client);
            bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_DOWNSTREAM_DISCONNECT);
        }
    }
}

esp_err_t modbus_proxy_start(void)
{
    marstek_mutex = xSemaphoreCreateMutex();
    if (marstek_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    proxy_upstream_init(&marstek_upstream);
    marstek_upstream.lock_context = marstek_mutex;
    marstek_upstream.lock = lock_upstream;
    marstek_upstream.unlock = unlock_upstream;
    marstek_upstream.connect = connect_upstream;
    marstek_upstream.close = close_upstream;
    marstek_upstream.now_ms = current_time_ms;
    marstek_upstream.state_changed = upstream_state_changed;

    if (xTaskCreate(listener_task, "modbus_listener", 4096, NULL, 5, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
