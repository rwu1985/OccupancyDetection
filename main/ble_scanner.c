#include "ble_scanner.h"

#include <string.h>
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_ble_api.h"
#include "esp_log.h"

static const char *TAG = "ble_scan";

QueueHandle_t ble_adv_queue = NULL;

#define BLE_ADV_QUEUE_SIZE 32
#define SCAN_INTERVAL      0x50  /* 50ms in units of 0.625ms */
#define SCAN_WINDOW        0x30  /* 30ms */

static esp_ble_scan_params_t scan_params = {
    .scan_type          = BLE_SCAN_TYPE_PASSIVE,
    .own_addr_type      = BLE_ADDR_TYPE_PUBLIC,
    .scan_filter_policy = BLE_SCAN_FILTER_ALLOW_ALL,
    .scan_interval      = SCAN_INTERVAL,
    .scan_window        = SCAN_WINDOW,
    .scan_duplicate     = BLE_SCAN_DUPLICATE_DISABLE,
};

static void parse_advertisement(esp_ble_gap_cb_param_t *param, ble_adv_data_t *out)
{
    memset(out, 0, sizeof(*out));
    memcpy(out->addr, param->scan_rst.bda, 6);
    out->addr_type = param->scan_rst.ble_addr_type;
    out->rssi = param->scan_rst.rssi;

    uint8_t *adv_data = param->scan_rst.ble_adv;
    uint8_t adv_len = param->scan_rst.adv_data_len;

    /* Parse manufacturer specific data (AD type 0xFF) */
    uint8_t mfr_len = 0;
    uint8_t *mfr_data = esp_ble_resolve_adv_data_by_type(
        adv_data, adv_len, ESP_BLE_AD_MANUFACTURER_SPECIFIC_TYPE, &mfr_len);
    if (mfr_data && mfr_len >= 2) {
        out->has_manufacturer_data = true;
        out->manufacturer_id = mfr_data[0] | (mfr_data[1] << 8);
        out->manufacturer_data = mfr_data;
        out->manufacturer_data_len = mfr_len;

        /* Apple continuity type */
        if (out->manufacturer_id == 0x004C && mfr_len >= 3) {
            out->apple_continuity_type = mfr_data[2];
        }
    }

    /* Parse complete local name (AD type 0x09) */
    uint8_t name_len = 0;
    uint8_t *name_data = esp_ble_resolve_adv_data_by_type(
        adv_data, adv_len, ESP_BLE_AD_TYPE_NAME_CMPL, &name_len);
    if (!name_data) {
        /* Try shortened name (AD type 0x08) */
        name_data = esp_ble_resolve_adv_data_by_type(
            adv_data, adv_len, ESP_BLE_AD_TYPE_NAME_SHORT, &name_len);
    }
    if (name_data && name_len > 0) {
        int copy_len = (name_len < MAX_NAME_LEN - 1) ? name_len : MAX_NAME_LEN - 1;
        memcpy(out->name, name_data, copy_len);
        out->name[copy_len] = '\0';
    }

    /* Parse appearance (AD type 0x19) */
    uint8_t app_len = 0;
    uint8_t *app_data = esp_ble_resolve_adv_data_by_type(
        adv_data, adv_len, ESP_BLE_AD_TYPE_APPEARANCE, &app_len);
    if (app_data && app_len >= 2) {
        out->has_appearance = true;
        out->appearance = app_data[0] | (app_data[1] << 8);
    }

    /* Parse 16-bit service UUIDs (AD types 0x02 complete, 0x03 incomplete) */
    out->num_service_uuids = 0;
    uint8_t svc_len = 0;
    uint8_t *svc_data = esp_ble_resolve_adv_data_by_type(
        adv_data, adv_len, ESP_BLE_AD_TYPE_16SRV_CMPL, &svc_len);
    if (!svc_data) {
        svc_data = esp_ble_resolve_adv_data_by_type(
            adv_data, adv_len, ESP_BLE_AD_TYPE_16SRV_PART, &svc_len);
    }
    if (svc_data && svc_len >= 2) {
        int n = svc_len / 2;
        if (n > MAX_SERVICE_UUIDS) n = MAX_SERVICE_UUIDS;
        for (int i = 0; i < n; i++) {
            out->service_uuids[i] = svc_data[i * 2] | (svc_data[i * 2 + 1] << 8);
        }
        out->num_service_uuids = n;
    }
}

static void gap_event_handler(esp_gap_ble_cb_event_t event,
                               esp_ble_gap_cb_param_t *param)
{
    switch (event) {
    case ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT:
        if (param->scan_param_cmpl.status == ESP_BT_STATUS_SUCCESS) {
            ESP_LOGI(TAG, "Scan params set, starting scan...");
            esp_ble_gap_start_scanning(0); /* Scan indefinitely */
        } else {
            ESP_LOGE(TAG, "Scan param set failed: %d", param->scan_param_cmpl.status);
        }
        break;

    case ESP_GAP_BLE_SCAN_RESULT_EVT:
        if (param->scan_rst.search_evt == ESP_GAP_SEARCH_INQ_RES_EVT) {
            ble_adv_data_t adv;
            parse_advertisement(param, &adv);
            /* Non-blocking send to queue */
            xQueueSend(ble_adv_queue, &adv, 0);
        }
        break;

    case ESP_GAP_BLE_SCAN_START_COMPLETE_EVT:
        if (param->scan_start_cmpl.status == ESP_BT_STATUS_SUCCESS) {
            ESP_LOGI(TAG, "BLE scan started");
        } else {
            ESP_LOGE(TAG, "Scan start failed: %d", param->scan_start_cmpl.status);
        }
        break;

    default:
        break;
    }
}

esp_err_t ble_scanner_init(void)
{
    ble_adv_queue = xQueueCreate(BLE_ADV_QUEUE_SIZE, sizeof(ble_adv_data_t));
    if (!ble_adv_queue) {
        ESP_LOGE(TAG, "Failed to create advertisement queue");
        return ESP_FAIL;
    }

    /* Release Classic BT memory to save ~54KB */
    ESP_ERROR_CHECK(esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT));

    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_bt_controller_init(&bt_cfg));
    ESP_ERROR_CHECK(esp_bt_controller_enable(ESP_BT_MODE_BLE));
    ESP_ERROR_CHECK(esp_bluedroid_init());
    ESP_ERROR_CHECK(esp_bluedroid_enable());

    ESP_ERROR_CHECK(esp_ble_gap_register_callback(gap_event_handler));
    ESP_ERROR_CHECK(esp_ble_gap_set_scan_params(&scan_params));

    ESP_LOGI(TAG, "BLE scanner initialized (interval=%d, window=%d)",
             SCAN_INTERVAL, SCAN_WINDOW);
    return ESP_OK;
}
