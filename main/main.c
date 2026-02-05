#include <stdio.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "ble_scanner.h"
#include "device_tracker.h"
#include "occupancy.h"
#include "web_server.h"
#include "wifi.h"

static const char *TAG = "main";

#define PROCESS_TASK_STACK  4096
#define WS_TASK_STACK       4096
#define WS_BROADCAST_MS     2000
#define PRUNE_INTERVAL_MS   10000

/**
 * Device processing task — runs on Core 0.
 * Reads parsed advertisements from the BLE scanner queue,
 * updates the device tracker, and periodically prunes stale devices.
 */
static void device_process_task(void *arg)
{
    ble_adv_data_t adv;
    TickType_t last_prune = xTaskGetTickCount();

    ESP_LOGI(TAG, "Device processing task started on core %d", xPortGetCoreID());

    while (1) {
        /* Block up to 1s waiting for advertisement data */
        if (xQueueReceive(ble_adv_queue, &adv, pdMS_TO_TICKS(1000)) == pdTRUE) {
            device_tracker_process(&adv);
        }

        /* Prune stale devices periodically */
        if ((xTaskGetTickCount() - last_prune) >= pdMS_TO_TICKS(PRUNE_INTERVAL_MS)) {
            device_tracker_prune();
            last_prune = xTaskGetTickCount();
        }
    }
}

/**
 * WebSocket broadcast task — pushes updates to connected clients every 2s.
 */
static void ws_broadcast_task(void *arg)
{
    ESP_LOGI(TAG, "WebSocket broadcast task started");

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(WS_BROADCAST_MS));
        web_server_ws_broadcast();
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== BLE Occupancy Detection System ===");

    /* Initialize NVS (required for WiFi) */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* Initialize WiFi + mDNS (blocks until connected) */
    ESP_ERROR_CHECK(wifi_init_sta());

    /* Initialize device tracker */
    device_tracker_init();

    /* Start HTTP/WebSocket server */
    ESP_ERROR_CHECK(web_server_start());

    /* Initialize BLE scanner (creates queue, starts scanning) */
    ESP_ERROR_CHECK(ble_scanner_init());

    /* Start device processing task pinned to Core 0 */
    xTaskCreatePinnedToCore(device_process_task, "dev_proc",
                            PROCESS_TASK_STACK, NULL, 5, NULL, 0);

    /* Start WebSocket broadcast task */
    xTaskCreate(ws_broadcast_task, "ws_bcast", WS_TASK_STACK, NULL, 3, NULL);

    ESP_LOGI(TAG, "System running. Dashboard: http://occupancy.local");
}
