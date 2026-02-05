#pragma once

#include "esp_err.h"
#include "device_tracker.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/** Queue handle for passing parsed advertisements to the processing task. */
extern QueueHandle_t ble_adv_queue;

/**
 * Initialize BLE controller and GAP scanning.
 * Starts passive scanning on Core 1.
 */
esp_err_t ble_scanner_init(void);
