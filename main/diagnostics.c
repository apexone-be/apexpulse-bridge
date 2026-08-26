#include "diagnostics.h"

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define DIAGNOSTIC_INTERVAL_MS 60000
#define DIAGNOSTIC_TASK_STACK_SIZE 3072

static const char *TAG = "diagnostics";
static portMUX_TYPE state_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t counters[BRIDGE_DIAGNOSTIC_COUNTER_COUNT];
static proxy_client_admission_t *registered_client_admission;
static int64_t last_request_us = -1;
static int64_t last_success_us = -1;
static bool upstream_connected;
static esp_reset_reason_t startup_reset_reason;

static const char *reset_reason_name(esp_reset_reason_t reason)
{
    switch (reason) {
    case ESP_RST_POWERON:
        return "power_on";
    case ESP_RST_EXT:
        return "external";
    case ESP_RST_SW:
        return "software";
    case ESP_RST_PANIC:
        return "panic";
    case ESP_RST_INT_WDT:
        return "interrupt_watchdog";
    case ESP_RST_TASK_WDT:
        return "task_watchdog";
    case ESP_RST_WDT:
        return "watchdog";
    case ESP_RST_DEEPSLEEP:
        return "deep_sleep";
    case ESP_RST_BROWNOUT:
        return "brownout";
    case ESP_RST_SDIO:
        return "sdio";
    case ESP_RST_UNKNOWN:
    default:
        return "unknown";
    }
}

void bridge_diagnostics_increment(bridge_diagnostic_counter_t counter)
{
    if (counter < 0 || counter >= BRIDGE_DIAGNOSTIC_COUNTER_COUNT) {
        return;
    }

    portENTER_CRITICAL(&state_lock);
    ++counters[counter];
    portEXIT_CRITICAL(&state_lock);
}

void bridge_diagnostics_set_client_admission(
    proxy_client_admission_t *admission)
{
    portENTER_CRITICAL(&state_lock);
    registered_client_admission = admission;
    portEXIT_CRITICAL(&state_lock);
}

void bridge_diagnostics_set_upstream_connected(bool connected)
{
    portENTER_CRITICAL(&state_lock);
    upstream_connected = connected;
    portEXIT_CRITICAL(&state_lock);
}

void bridge_diagnostics_note_request(void)
{
    const int64_t now_us = esp_timer_get_time();
    portENTER_CRITICAL(&state_lock);
    last_request_us = now_us;
    portEXIT_CRITICAL(&state_lock);
}

void bridge_diagnostics_note_transaction_success(void)
{
    const int64_t now_us = esp_timer_get_time();
    portENTER_CRITICAL(&state_lock);
    ++counters[BRIDGE_DIAGNOSTIC_TRANSACTION_SUCCESS];
    last_success_us = now_us;
    portEXIT_CRITICAL(&state_lock);
}

static int64_t age_seconds(int64_t timestamp_us, int64_t now_us)
{
    return timestamp_us < 0 ? -1 : (now_us - timestamp_us) / 1000000;
}

static void diagnostics_task(void *argument)
{
    (void)argument;
    uint32_t snapshot[BRIDGE_DIAGNOSTIC_COUNTER_COUNT];

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(DIAGNOSTIC_INTERVAL_MS));

        proxy_client_admission_t *admission;
        int64_t request_us;
        int64_t success_us;
        bool connected;
        portENTER_CRITICAL(&state_lock);
        for (size_t index = 0; index < BRIDGE_DIAGNOSTIC_COUNTER_COUNT; ++index) {
            snapshot[index] = counters[index];
        }
        admission = registered_client_admission;
        request_us = last_request_us;
        success_us = last_success_us;
        connected = upstream_connected;
        portEXIT_CRITICAL(&state_lock);

        proxy_client_admission_stats_t clients = {0};
        if (admission != NULL) {
            proxy_client_admission_snapshot(admission, &clients);
        }

        const int64_t now_us = esp_timer_get_time();
        ESP_LOGI(TAG,
                 "summary uptime=%" PRIu64 "s reset=%s heap_free=%" PRIu32
                 " heap_min=%" PRIu32 " wifi_disc=%" PRIu32
                 " wifi_reconn=%" PRIu32 " client_conn=%" PRIu32
                 " client_disc=%" PRIu32 " clients_active=%" PRIu32
                 " clients_peak=%" PRIu32 " clients_rejected=%" PRIu32
                 " accept_fail=%" PRIu32 " accept_exhaust=%" PRIu32
                 " upstream_connected=%u upstream_attempt=%" PRIu32
                 " upstream_conn=%" PRIu32 " upstream_fail=%" PRIu32
                 " upstream_err=%" PRIu32 " tx_ok=%" PRIu32
                 " last_request_age=%" PRId64 "s last_success_age=%" PRId64 "s",
                 (uint64_t)(now_us / 1000000),
                 reset_reason_name(startup_reset_reason), esp_get_free_heap_size(),
                 esp_get_minimum_free_heap_size(),
                 snapshot[BRIDGE_DIAGNOSTIC_WIFI_DISCONNECT],
                 snapshot[BRIDGE_DIAGNOSTIC_WIFI_RECONNECT],
                 snapshot[BRIDGE_DIAGNOSTIC_DOWNSTREAM_CONNECT],
                 snapshot[BRIDGE_DIAGNOSTIC_DOWNSTREAM_DISCONNECT],
                 clients.active, clients.peak, clients.rejected,
                 snapshot[BRIDGE_DIAGNOSTIC_ACCEPT_FAILURE],
                 snapshot[BRIDGE_DIAGNOSTIC_ACCEPT_SOCKET_EXHAUSTION],
                 connected ? 1U : 0U,
                 snapshot[BRIDGE_DIAGNOSTIC_UPSTREAM_CONNECT_ATTEMPT],
                 snapshot[BRIDGE_DIAGNOSTIC_UPSTREAM_CONNECT],
                 snapshot[BRIDGE_DIAGNOSTIC_UPSTREAM_FAILURE],
                 snapshot[BRIDGE_DIAGNOSTIC_UPSTREAM_ERROR],
                 snapshot[BRIDGE_DIAGNOSTIC_TRANSACTION_SUCCESS],
                 age_seconds(request_us, now_us), age_seconds(success_us, now_us));
    }
}

esp_err_t bridge_diagnostics_start(void)
{
    startup_reset_reason = esp_reset_reason();
    ESP_LOGI(TAG, "startup reset=%s (%d)", reset_reason_name(startup_reset_reason),
             startup_reset_reason);

    if (xTaskCreate(diagnostics_task, "diagnostics", DIAGNOSTIC_TASK_STACK_SIZE,
                    NULL, 1, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
