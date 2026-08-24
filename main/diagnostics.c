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
static portMUX_TYPE counter_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t counters[BRIDGE_DIAGNOSTIC_COUNTER_COUNT];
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

    portENTER_CRITICAL(&counter_lock);
    ++counters[counter];
    portEXIT_CRITICAL(&counter_lock);
}

static void diagnostics_task(void *argument)
{
    (void)argument;
    uint32_t snapshot[BRIDGE_DIAGNOSTIC_COUNTER_COUNT];

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(DIAGNOSTIC_INTERVAL_MS));

        portENTER_CRITICAL(&counter_lock);
        for (size_t index = 0; index < BRIDGE_DIAGNOSTIC_COUNTER_COUNT; ++index) {
            snapshot[index] = counters[index];
        }
        portEXIT_CRITICAL(&counter_lock);

        ESP_LOGI(TAG,
                 "summary uptime=%" PRIu64 "s reset=%s heap_free=%" PRIu32
                 " heap_min=%" PRIu32 " wifi_disc=%" PRIu32
                 " wifi_reconn=%" PRIu32 " client_conn=%" PRIu32
                 " client_disc=%" PRIu32 " upstream_conn=%" PRIu32
                 " upstream_fail=%" PRIu32 " upstream_err=%" PRIu32
                 " tx_ok=%" PRIu32,
                 (uint64_t)(esp_timer_get_time() / 1000000),
                 reset_reason_name(startup_reset_reason), esp_get_free_heap_size(),
                 esp_get_minimum_free_heap_size(),
                 snapshot[BRIDGE_DIAGNOSTIC_WIFI_DISCONNECT],
                 snapshot[BRIDGE_DIAGNOSTIC_WIFI_RECONNECT],
                 snapshot[BRIDGE_DIAGNOSTIC_DOWNSTREAM_CONNECT],
                 snapshot[BRIDGE_DIAGNOSTIC_DOWNSTREAM_DISCONNECT],
                 snapshot[BRIDGE_DIAGNOSTIC_UPSTREAM_CONNECT],
                 snapshot[BRIDGE_DIAGNOSTIC_UPSTREAM_FAILURE],
                 snapshot[BRIDGE_DIAGNOSTIC_UPSTREAM_ERROR],
                 snapshot[BRIDGE_DIAGNOSTIC_TRANSACTION_SUCCESS]);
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
