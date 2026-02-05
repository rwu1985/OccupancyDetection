#pragma once

#include "esp_err.h"

/**
 * Initialize WiFi in STA mode and connect using Kconfig credentials.
 * Blocks until connected or max retries exhausted.
 * Also starts mDNS with hostname "occupancy".
 */
esp_err_t wifi_init_sta(void);
