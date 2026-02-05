#include "web_server.h"

#include <string.h>
#include "cJSON.h"
#include "device_tracker.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "occupancy.h"

static const char *TAG = "webserver";

/* Embedded dashboard HTML (linked by CMake EMBED_TXTFILES) */
extern const char dashboard_html_start[] asm("_binary_dashboard_html_start");
extern const char dashboard_html_end[]   asm("_binary_dashboard_html_end");

static httpd_handle_t s_server = NULL;

/* Track WebSocket file descriptors for broadcast */
#define MAX_WS_CLIENTS 4
static int s_ws_fds[MAX_WS_CLIENTS];
static int s_ws_count = 0;

static char *build_json_response(void)
{
    int dev_count = 0;
    const tracked_device_t *devices = device_tracker_get_devices(&dev_count);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "occupancy_estimate", occupancy_get_estimate());
    cJSON_AddNumberToObject(root, "occupant_devices", occupancy_get_occupant_count());

    cJSON *arr = cJSON_AddArrayToObject(root, "devices");
    for (int i = 0; i < dev_count; i++) {
        if (!devices[i].active) continue;

        cJSON *dev = cJSON_CreateObject();

        char mac[18];
        snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
                 devices[i].addr[0], devices[i].addr[1], devices[i].addr[2],
                 devices[i].addr[3], devices[i].addr[4], devices[i].addr[5]);
        cJSON_AddStringToObject(dev, "mac", mac);
        cJSON_AddStringToObject(dev, "name",
                                devices[i].name[0] ? devices[i].name : "-");
        cJSON_AddStringToObject(dev, "type", device_type_str(devices[i].type));
        cJSON_AddNumberToObject(dev, "rssi", (int)devices[i].rssi_filtered);
        cJSON_AddNumberToObject(dev, "distance", devices[i].distance);
        cJSON_AddBoolToObject(dev, "is_occupant", devices[i].is_occupant);

        /* RSSI zone */
        const char *zone = "Far";
        if (devices[i].rssi_filtered > -50) zone = "Immediate";
        else if (devices[i].rssi_filtered > -77) zone = "Near";
        cJSON_AddStringToObject(dev, "zone", zone);

        cJSON_AddItemToArray(arr, dev);
    }

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json;
}

/* GET / — serve dashboard */
static esp_err_t dashboard_handler(httpd_req_t *req)
{
    size_t len = dashboard_html_end - dashboard_html_start;
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, dashboard_html_start, len);
}

/* GET /api/devices — JSON API */
static esp_err_t api_devices_handler(httpd_req_t *req)
{
    char *json = build_json_response();
    if (!json) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    esp_err_t ret = httpd_resp_send(req, json, strlen(json));
    free(json);
    return ret;
}

/* WebSocket handler */
static esp_err_t ws_handler(httpd_req_t *req)
{
    if (req->method == HTTP_GET) {
        /* New WebSocket connection */
        int fd = httpd_req_to_sockfd(req);
        if (s_ws_count < MAX_WS_CLIENTS) {
            s_ws_fds[s_ws_count++] = fd;
            ESP_LOGI(TAG, "WebSocket client connected (fd=%d, total=%d)", fd, s_ws_count);
        }
        return ESP_OK;
    }

    /* Handle incoming WebSocket frame (we don't expect data, just ignore) */
    httpd_ws_frame_t ws_pkt;
    memset(&ws_pkt, 0, sizeof(ws_pkt));
    ws_pkt.type = HTTPD_WS_TYPE_TEXT;

    esp_err_t ret = httpd_ws_recv_frame(req, &ws_pkt, 0);
    if (ret != ESP_OK) {
        ESP_LOGD(TAG, "ws recv error: %s", esp_err_to_name(ret));
    }
    return ESP_OK;
}

void web_server_ws_broadcast(void)
{
    if (!s_server || s_ws_count == 0) return;

    char *json = build_json_response();
    if (!json) return;

    httpd_ws_frame_t ws_pkt = {
        .type = HTTPD_WS_TYPE_TEXT,
        .payload = (uint8_t *)json,
        .len = strlen(json),
    };

    int new_count = 0;
    for (int i = 0; i < s_ws_count; i++) {
        esp_err_t ret = httpd_ws_send_frame_async(s_server, s_ws_fds[i], &ws_pkt);
        if (ret == ESP_OK) {
            s_ws_fds[new_count++] = s_ws_fds[i];
        } else {
            ESP_LOGD(TAG, "WebSocket client fd=%d disconnected", s_ws_fds[i]);
        }
    }
    s_ws_count = new_count;

    free(json);
}

esp_err_t web_server_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;
    config.max_uri_handlers = 8;
    config.stack_size = 8192;

    esp_err_t ret = httpd_start(&s_server, &config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start HTTP server: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Register URI handlers */
    const httpd_uri_t dashboard_uri = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = dashboard_handler,
    };
    httpd_register_uri_handler(s_server, &dashboard_uri);

    const httpd_uri_t api_uri = {
        .uri = "/api/devices",
        .method = HTTP_GET,
        .handler = api_devices_handler,
    };
    httpd_register_uri_handler(s_server, &api_uri);

    const httpd_uri_t ws_uri = {
        .uri = "/ws",
        .method = HTTP_GET,
        .handler = ws_handler,
        .is_websocket = true,
    };
    httpd_register_uri_handler(s_server, &ws_uri);

    ESP_LOGI(TAG, "HTTP server started on port 80");
    return ESP_OK;
}
