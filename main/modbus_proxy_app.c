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
#include "lwip/sockets.h"
#include "proxy_client_admission.h"
#include "proxy_session.h"
#include "proxy_upstream.h"

#define MODBUS_TCP_LISTEN_PORT 502
#define LISTEN_BACKLOG 8
#define DOWNSTREAM_CLIENT_LIMIT 4
#define CLIENT_TASK_STACK_SIZE 4096
#define LISTENER_TASK_STACK_SIZE 4096
#define DOWNSTREAM_KEEPALIVE_IDLE_SECONDS 60
#define DOWNSTREAM_KEEPALIVE_INTERVAL_SECONDS 10
#define DOWNSTREAM_KEEPALIVE_PROBES 3
#define DOWNSTREAM_SEND_TIMEOUT_MS 10000
#define ACCEPT_ERROR_LOG_INTERVAL_MS 5000

static const char *TAG = "modbus_proxy";

typedef struct {
    proxy_upstream_t upstream;
    proxy_client_admission_t admission;
    SemaphoreHandle_t upstream_mutex;
    SemaphoreHandle_t admission_mutex;
    struct in_addr battery_address;
    int listener_socket;
    TaskHandle_t listener_task;
} proxy_runtime_t;

typedef struct {
    int socket_fd;
    char peer[INET_ADDRSTRLEN];
    uint16_t peer_port;
    bool admitted;
} client_context_t;

static proxy_runtime_t proxy_runtime = {
    .listener_socket = -1,
};

static int64_t current_time_ms(void *context)
{
    (void)context;
    return esp_timer_get_time() / 1000;
}

static int lock_mutex(void *context)
{
    return xSemaphoreTake((SemaphoreHandle_t)context, portMAX_DELAY) == pdTRUE ? 0
                                                                              : -1;
}

static void unlock_mutex(void *context)
{
    xSemaphoreGive((SemaphoreHandle_t)context);
}

static void close_downstream_socket(int socket_fd)
{
    shutdown(socket_fd, SHUT_RDWR);
    close(socket_fd);
    bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_DOWNSTREAM_DISCONNECT);
}

static bool set_socket_option(int socket_fd, int level, int option,
                              const void *value, socklen_t value_length,
                              const char *name)
{
    if (setsockopt(socket_fd, level, option, value, value_length) == 0) {
        return true;
    }
    ESP_LOGE(TAG, "Unable to set %s: errno=%d", name, errno);
    return false;
}

static bool configure_downstream_socket(int socket_fd)
{
    const int enabled = 1;
    const int keepalive_idle = DOWNSTREAM_KEEPALIVE_IDLE_SECONDS;
    const int keepalive_interval = DOWNSTREAM_KEEPALIVE_INTERVAL_SECONDS;
    const int keepalive_probes = DOWNSTREAM_KEEPALIVE_PROBES;
    const struct timeval send_timeout = {
        .tv_sec = DOWNSTREAM_SEND_TIMEOUT_MS / 1000,
        .tv_usec = (DOWNSTREAM_SEND_TIMEOUT_MS % 1000) * 1000,
    };

    return set_socket_option(socket_fd, SOL_SOCKET, SO_KEEPALIVE, &enabled,
                             sizeof(enabled), "downstream SO_KEEPALIVE") &&
           set_socket_option(socket_fd, IPPROTO_TCP, TCP_KEEPIDLE,
                             &keepalive_idle, sizeof(keepalive_idle),
                             "downstream TCP_KEEPIDLE") &&
           set_socket_option(socket_fd, IPPROTO_TCP, TCP_KEEPINTVL,
                             &keepalive_interval, sizeof(keepalive_interval),
                             "downstream TCP_KEEPINTVL") &&
           set_socket_option(socket_fd, IPPROTO_TCP, TCP_KEEPCNT,
                             &keepalive_probes, sizeof(keepalive_probes),
                             "downstream TCP_KEEPCNT") &&
           set_socket_option(socket_fd, SOL_SOCKET, SO_SNDTIMEO, &send_timeout,
                             sizeof(send_timeout), "downstream SO_SNDTIMEO");
}

static int connect_upstream(void *context)
{
    proxy_runtime_t *runtime = context;
    bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_CONNECT_ATTEMPT);

    const int socket_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket_fd < 0) {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_FAILURE);
        ESP_LOGE(TAG, "Unable to create upstream socket: errno=%d", errno);
        return -1;
    }

    const int keepalive = 1;
    const struct timeval timeout = {
        .tv_sec = APEXPULSE_UPSTREAM_TIMEOUT_MS / 1000,
        .tv_usec = (APEXPULSE_UPSTREAM_TIMEOUT_MS % 1000) * 1000,
    };
    if (!set_socket_option(socket_fd, SOL_SOCKET, SO_KEEPALIVE, &keepalive,
                           sizeof(keepalive), "upstream SO_KEEPALIVE") ||
        !set_socket_option(socket_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout,
                           sizeof(timeout), "upstream SO_RCVTIMEO") ||
        !set_socket_option(socket_fd, SOL_SOCKET, SO_SNDTIMEO, &timeout,
                           sizeof(timeout), "upstream SO_SNDTIMEO")) {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_FAILURE);
        close(socket_fd);
        return -1;
    }

    const struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = htons(APEXPULSE_MARSTEK_PORT),
        .sin_addr = runtime->battery_address,
    };
    ESP_LOGI(TAG, "Connecting upstream to %s:%u", APEXPULSE_MARSTEK_IPV4,
             (unsigned)APEXPULSE_MARSTEK_PORT);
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
    bridge_diagnostics_set_upstream_connected(connected);
    if (connected) {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_CONNECT);
        ESP_LOGI(TAG, "Upstream connected to %s:%u", APEXPULSE_MARSTEK_IPV4,
                 (unsigned)APEXPULSE_MARSTEK_PORT);
    } else {
        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_UPSTREAM_FAILURE);
        ESP_LOGW(TAG, "Upstream disconnected after transaction failure");
    }
}

static void log_transaction(void *context, const proxy_session_event_t *event)
{
    const client_context_t *client = context;
    bridge_diagnostics_note_request();
    if (event->upstream_result == PROXY_UPSTREAM_OK) {
        bridge_diagnostics_note_transaction_success();
        ESP_LOGI(TAG,
                 "client=%s:%u tx=%u function=0x%02x request=%u response=%u "
                 "wait=%" PRId64 "ms upstream=%" PRId64 "ms total=%" PRId64 "ms",
                 client->peer, (unsigned)client->peer_port,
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
                 "upstream_error=%d sent=%u wait=%" PRId64
                 "ms upstream=%" PRId64 "ms total=%" PRId64 "ms",
                 client->peer, (unsigned)client->peer_port,
                 (unsigned)event->request.transaction_id,
                 (unsigned)event->request.function_code,
                 (unsigned)event->request.adu_length,
                 (unsigned)event->response_length, event->upstream_result,
                 (unsigned)event->upstream_metrics.request_bytes_sent,
                 event->upstream_metrics.queue_wait_ms,
                 event->upstream_metrics.upstream_response_ms,
                 event->total_request_ms);
    }
}

static void release_client_admission(client_context_t *client)
{
    if (!client->admitted) {
        return;
    }
    if (!proxy_client_admission_release(&proxy_runtime.admission)) {
        ESP_LOGE(TAG, "Client admission release failed");
    }
    client->admitted = false;
}

static void client_task(void *argument)
{
    client_context_t *client = argument;
    const proxy_session_result_t result = proxy_run_client_session(
        client->socket_fd, &proxy_runtime.upstream, log_transaction, client);

    ESP_LOGI(TAG, "Client disconnected: %s:%u reason=%d", client->peer,
             (unsigned)client->peer_port, result);
    close_downstream_socket(client->socket_fd);
    release_client_admission(client);
    free(client);
    vTaskDelete(NULL);
}

static esp_err_t prepare_listener(void)
{
    const int listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener < 0) {
        ESP_LOGE(TAG, "Unable to create listener socket: errno=%d", errno);
        return ESP_FAIL;
    }

    const int reuse = 1;
    if (!set_socket_option(listener, SOL_SOCKET, SO_REUSEADDR, &reuse,
                           sizeof(reuse), "listener SO_REUSEADDR")) {
        close(listener);
        return ESP_FAIL;
    }

    const struct sockaddr_in address = {
        .sin_family = AF_INET,
        .sin_port = htons(MODBUS_TCP_LISTEN_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(listener, (const struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(listener, LISTEN_BACKLOG) < 0) {
        ESP_LOGE(TAG, "Unable to listen on port %u: errno=%d",
                 (unsigned)MODBUS_TCP_LISTEN_PORT, errno);
        close(listener);
        return ESP_FAIL;
    }
    proxy_runtime.listener_socket = listener;
    return ESP_OK;
}

static void listener_task(void *argument)
{
    (void)argument;
    int64_t last_accept_error_log_ms = -ACCEPT_ERROR_LOG_INTERVAL_MS;
    uint32_t suppressed_accept_errors = 0;

    ESP_LOGI(TAG, "Listening on Modbus TCP port %u for battery %s:%u",
             (unsigned)MODBUS_TCP_LISTEN_PORT, APEXPULSE_MARSTEK_IPV4,
             (unsigned)APEXPULSE_MARSTEK_PORT);

    for (;;) {
        struct sockaddr_in peer_address;
        socklen_t peer_length = sizeof(peer_address);
        const int client_socket =
            accept(proxy_runtime.listener_socket,
                   (struct sockaddr *)&peer_address, &peer_length);
        if (client_socket < 0) {
            const int accept_errno = errno;
            bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_ACCEPT_FAILURE);
            if (accept_errno == ENFILE || accept_errno == EMFILE) {
                bridge_diagnostics_increment(
                    BRIDGE_DIAGNOSTIC_ACCEPT_SOCKET_EXHAUSTION);
            }

            const int64_t now_ms = current_time_ms(NULL);
            if (now_ms - last_accept_error_log_ms >= ACCEPT_ERROR_LOG_INTERVAL_MS) {
                ESP_LOGW(TAG,
                         "Client accept failed: errno=%d suppressed=%" PRIu32,
                         accept_errno, suppressed_accept_errors);
                last_accept_error_log_ms = now_ms;
                suppressed_accept_errors = 0;
            } else {
                ++suppressed_accept_errors;
            }
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        bridge_diagnostics_increment(BRIDGE_DIAGNOSTIC_DOWNSTREAM_CONNECT);
        if (!configure_downstream_socket(client_socket)) {
            close_downstream_socket(client_socket);
            continue;
        }
        if (!proxy_client_admission_try_acquire(&proxy_runtime.admission)) {
            ESP_LOGW(TAG, "Downstream client rejected: four-client limit reached");
            close_downstream_socket(client_socket);
            continue;
        }

        client_context_t *client = calloc(1, sizeof(*client));
        if (client == NULL) {
            ESP_LOGE(TAG, "Unable to allocate client context");
            proxy_client_admission_release(&proxy_runtime.admission);
            close_downstream_socket(client_socket);
            continue;
        }
        client->socket_fd = client_socket;
        client->admitted = true;
        client->peer_port = ntohs(peer_address.sin_port);
        inet_ntop(AF_INET, &peer_address.sin_addr, client->peer, sizeof(client->peer));
        ESP_LOGI(TAG, "Client connected: %s:%u", client->peer,
                 (unsigned)client->peer_port);

        if (xTaskCreate(client_task, "modbus_client", CLIENT_TASK_STACK_SIZE, client,
                        5, NULL) != pdPASS) {
            ESP_LOGE(TAG, "Unable to create task for client %s:%u", client->peer,
                     (unsigned)client->peer_port);
            release_client_admission(client);
            close_downstream_socket(client_socket);
            free(client);
        }
    }
}

static void cleanup_startup_resources(void)
{
    if (proxy_runtime.listener_task != NULL) {
        vTaskDelete(proxy_runtime.listener_task);
        proxy_runtime.listener_task = NULL;
    }
    if (proxy_runtime.listener_socket >= 0) {
        close(proxy_runtime.listener_socket);
        proxy_runtime.listener_socket = -1;
    }
    if (proxy_runtime.upstream_mutex != NULL) {
        vSemaphoreDelete(proxy_runtime.upstream_mutex);
        proxy_runtime.upstream_mutex = NULL;
    }
    if (proxy_runtime.admission_mutex != NULL) {
        vSemaphoreDelete(proxy_runtime.admission_mutex);
        proxy_runtime.admission_mutex = NULL;
    }
}

esp_err_t modbus_proxy_start(void)
{
    if (APEXPULSE_MARSTEK_PORT <= 0 || APEXPULSE_MARSTEK_PORT > UINT16_MAX ||
        APEXPULSE_UPSTREAM_TIMEOUT_MS <= 0 ||
        inet_pton(AF_INET, APEXPULSE_MARSTEK_IPV4,
                  &proxy_runtime.battery_address) != 1) {
        ESP_LOGE(TAG, "Invalid battery configuration");
        return ESP_ERR_INVALID_ARG;
    }

    proxy_runtime.listener_socket = -1;
    proxy_runtime.listener_task = NULL;
    proxy_runtime.upstream_mutex = xSemaphoreCreateMutex();
    if (proxy_runtime.upstream_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }
    proxy_runtime.admission_mutex = xSemaphoreCreateMutex();
    if (proxy_runtime.admission_mutex == NULL) {
        cleanup_startup_resources();
        return ESP_ERR_NO_MEM;
    }

    proxy_upstream_init(&proxy_runtime.upstream);
    proxy_runtime.upstream.lock_context = proxy_runtime.upstream_mutex;
    proxy_runtime.upstream.lock = lock_mutex;
    proxy_runtime.upstream.unlock = unlock_mutex;
    proxy_runtime.upstream.connection_context = &proxy_runtime;
    proxy_runtime.upstream.connect = connect_upstream;
    proxy_runtime.upstream.close = close_upstream;
    proxy_runtime.upstream.now_ms = current_time_ms;
    proxy_runtime.upstream.state_changed = upstream_state_changed;

    proxy_client_admission_init(&proxy_runtime.admission,
                                DOWNSTREAM_CLIENT_LIMIT);
    proxy_runtime.admission.lock_context = proxy_runtime.admission_mutex;
    proxy_runtime.admission.lock = lock_mutex;
    proxy_runtime.admission.unlock = unlock_mutex;

    if (prepare_listener() != ESP_OK) {
        cleanup_startup_resources();
        return ESP_FAIL;
    }
    bridge_diagnostics_set_client_admission(&proxy_runtime.admission);
    if (xTaskCreate(listener_task, "modbus_listener", LISTENER_TASK_STACK_SIZE,
                    NULL, 5, &proxy_runtime.listener_task) != pdPASS) {
        bridge_diagnostics_set_client_admission(NULL);
        cleanup_startup_resources();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
