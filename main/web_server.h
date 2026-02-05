#pragma once

#include "esp_err.h"

/**
 * Start the HTTP server with REST API and WebSocket endpoints.
 * - GET /          → dashboard HTML
 * - GET /api/devices → JSON device list + occupancy
 * - GET /ws        → WebSocket for real-time updates
 */
esp_err_t web_server_start(void);

/**
 * Broadcast current device/occupancy state to all connected WebSocket clients.
 * Called periodically from a task.
 */
void web_server_ws_broadcast(void);
