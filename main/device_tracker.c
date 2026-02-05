#include "device_tracker.h"

#include <string.h>
#include <math.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "tracker";

static tracked_device_t s_devices[MAX_DEVICES];
static int s_device_count = 0;
static SemaphoreHandle_t s_mutex;

/* Manufacturer IDs */
#define MFR_APPLE       0x004C
#define MFR_MICROSOFT   0x0006
#define MFR_SAMSUNG     0x0075
#define MFR_GOOGLE      0x00E0

/* Apple Continuity subtypes */
#define APPLE_AIRPODS       0x07
#define APPLE_NEARBY_INFO   0x0F
#define APPLE_FIND_MY       0x10
#define APPLE_WATCH         0x0A
#define APPLE_HOTSPOT       0x0D

/* GAP Appearance categories (bits 15-6) */
#define APPEARANCE_PHONE    64
#define APPEARANCE_COMPUTER 128
#define APPEARANCE_WATCH    192
#define APPEARANCE_HR       832
#define APPEARANCE_HID      960

/* Service UUIDs */
#define SVC_HEART_RATE  0x180D
#define SVC_HID         0x1812
#define SVC_PHONE_ALERT 0x180E
#define SVC_EDDYSTONE   0xFEAA

void device_tracker_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    memset(s_devices, 0, sizeof(s_devices));
    s_device_count = 0;
    ESP_LOGI(TAG, "Device tracker initialized (max %d devices)", MAX_DEVICES);
}

const char *device_type_str(device_type_t type)
{
    switch (type) {
        case DEV_TYPE_PHONE:            return "Phone";
        case DEV_TYPE_COMPUTER:         return "Computer";
        case DEV_TYPE_WATCH:            return "Watch";
        case DEV_TYPE_EARBUDS:          return "Earbuds";
        case DEV_TYPE_FITNESS_TRACKER:  return "Fitness Tracker";
        case DEV_TYPE_TABLET:           return "Tablet";
        case DEV_TYPE_BEACON:           return "Beacon";
        case DEV_TYPE_HID:              return "HID";
        case DEV_TYPE_OTHER:            return "Other";
        default:                        return "Unknown";
    }
}

static bool is_random_addr(const uint8_t *addr)
{
    /* Locally administered bit: second hex char in {2, 6, A, E} */
    uint8_t high_nibble = (addr[0] >> 4) & 0x0F;
    (void)high_nibble;
    return (addr[0] & 0x02) != 0;
}

static device_type_t classify_by_appearance(uint16_t appearance)
{
    uint16_t category = appearance >> 6;
    switch (category) {
        case APPEARANCE_PHONE / 64:     return DEV_TYPE_PHONE;    /* 1 -> 64>>6 */
        case APPEARANCE_COMPUTER / 64:  return DEV_TYPE_COMPUTER; /* 2 */
        case APPEARANCE_WATCH / 64:     return DEV_TYPE_WATCH;    /* 3 */
        case APPEARANCE_HR / 64:        return DEV_TYPE_FITNESS_TRACKER; /* 13 */
        case APPEARANCE_HID / 64:       return DEV_TYPE_HID;      /* 15 */
        default:                        return DEV_TYPE_UNKNOWN;
    }
}

static device_type_t classify_by_service_uuids(const uint16_t *uuids, uint8_t count)
{
    for (int i = 0; i < count; i++) {
        switch (uuids[i]) {
            case SVC_HEART_RATE:    return DEV_TYPE_FITNESS_TRACKER;
            case SVC_HID:           return DEV_TYPE_HID;
            case SVC_PHONE_ALERT:   return DEV_TYPE_PHONE;
            case SVC_EDDYSTONE:     return DEV_TYPE_BEACON;
        }
    }
    return DEV_TYPE_UNKNOWN;
}

static device_type_t classify_by_manufacturer(uint16_t mfr_id, uint8_t apple_type)
{
    if (mfr_id == MFR_APPLE) {
        switch (apple_type) {
            case APPLE_AIRPODS:     return DEV_TYPE_EARBUDS;
            case APPLE_NEARBY_INFO: return DEV_TYPE_PHONE;
            case APPLE_FIND_MY:     return DEV_TYPE_OTHER;
            case APPLE_WATCH:       return DEV_TYPE_WATCH;
            case APPLE_HOTSPOT:     return DEV_TYPE_PHONE;
            default:                return DEV_TYPE_OTHER;
        }
    }
    if (mfr_id == MFR_MICROSOFT) return DEV_TYPE_COMPUTER;
    if (mfr_id == MFR_SAMSUNG)   return DEV_TYPE_PHONE;
    if (mfr_id == MFR_GOOGLE)    return DEV_TYPE_PHONE;
    return DEV_TYPE_UNKNOWN;
}

static device_type_t classify_by_name(const char *name)
{
    if (name[0] == '\0') return DEV_TYPE_UNKNOWN;

    /* Case-insensitive substring checks for common patterns */
    /* Simple approach: iterate and match known prefixes/keywords */
    const char *n = name;
    /* Check for common device name patterns */
    if (strstr(n, "iPhone") || strstr(n, "Pixel") || strstr(n, "Galaxy") ||
        strstr(n, "Phone"))
        return DEV_TYPE_PHONE;
    if (strstr(n, "Watch") || strstr(n, "Band") || strstr(n, "Fitbit"))
        return DEV_TYPE_WATCH;
    if (strstr(n, "AirPod") || strstr(n, "Buds") || strstr(n, "Beats") ||
        strstr(n, "JBL") || strstr(n, "WF-") || strstr(n, "WH-"))
        return DEV_TYPE_EARBUDS;
    if (strstr(n, "iPad") || strstr(n, "Tab"))
        return DEV_TYPE_TABLET;
    if (strstr(n, "MacBook") || strstr(n, "Surface") || strstr(n, "Laptop"))
        return DEV_TYPE_COMPUTER;
    if (strstr(n, "Beacon") || strstr(n, "Tile") || strstr(n, "AirTag"))
        return DEV_TYPE_BEACON;

    return DEV_TYPE_UNKNOWN;
}

static device_type_t classify_device(const ble_adv_data_t *adv)
{
    device_type_t type;

    /* Priority: appearance > service UUID > manufacturer > name */
    if (adv->has_appearance) {
        type = classify_by_appearance(adv->appearance);
        if (type != DEV_TYPE_UNKNOWN) return type;
    }

    type = classify_by_service_uuids(adv->service_uuids, adv->num_service_uuids);
    if (type != DEV_TYPE_UNKNOWN) return type;

    if (adv->has_manufacturer_data) {
        type = classify_by_manufacturer(adv->manufacturer_id, adv->apple_continuity_type);
        if (type != DEV_TYPE_UNKNOWN) return type;
    }

    type = classify_by_name(adv->name);
    if (type != DEV_TYPE_UNKNOWN) return type;

    return DEV_TYPE_UNKNOWN;
}

static uint32_t generate_fingerprint(const ble_adv_data_t *adv)
{
    /* Simple hash of persistent fields that survive MAC rotation */
    uint32_t hash = 2166136261u; /* FNV-1a offset basis */

    /* Manufacturer ID */
    hash ^= adv->manufacturer_id;
    hash *= 16777619u;

    /* Apple continuity type */
    hash ^= adv->apple_continuity_type;
    hash *= 16777619u;

    /* Service UUIDs (sorted for consistency) */
    uint16_t sorted[MAX_SERVICE_UUIDS];
    int n = adv->num_service_uuids;
    memcpy(sorted, adv->service_uuids, n * sizeof(uint16_t));
    /* Simple insertion sort */
    for (int i = 1; i < n; i++) {
        uint16_t key = sorted[i];
        int j = i - 1;
        while (j >= 0 && sorted[j] > key) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = key;
    }
    for (int i = 0; i < n; i++) {
        hash ^= sorted[i];
        hash *= 16777619u;
    }

    /* Appearance */
    hash ^= adv->appearance;
    hash *= 16777619u;

    return hash;
}

static float calc_distance(float rssi)
{
    if (rssi >= 0) return 0.0f;
    return powf(10.0f, (TX_POWER_REF - rssi) / (10.0f * PATH_LOSS_EXPONENT));
}

static tracked_device_t *find_by_fingerprint(uint32_t fp)
{
    /* Fingerprint 0 is not useful for matching (all-zero fields) */
    if (fp == 2166136261u) return NULL; /* Default hash with no distinguishing data */

    for (int i = 0; i < s_device_count; i++) {
        if (s_devices[i].active && s_devices[i].fingerprint == fp) {
            return &s_devices[i];
        }
    }
    return NULL;
}

static tracked_device_t *find_by_mac(const uint8_t *addr)
{
    for (int i = 0; i < s_device_count; i++) {
        if (s_devices[i].active && memcmp(s_devices[i].addr, addr, 6) == 0) {
            return &s_devices[i];
        }
    }
    return NULL;
}

static tracked_device_t *alloc_device(void)
{
    /* Find an inactive slot first */
    for (int i = 0; i < s_device_count; i++) {
        if (!s_devices[i].active) return &s_devices[i];
    }
    if (s_device_count < MAX_DEVICES) {
        return &s_devices[s_device_count++];
    }
    /* Array full — evict oldest device */
    int64_t oldest_time = INT64_MAX;
    int oldest_idx = 0;
    for (int i = 0; i < MAX_DEVICES; i++) {
        if (s_devices[i].last_seen < oldest_time) {
            oldest_time = s_devices[i].last_seen;
            oldest_idx = i;
        }
    }
    return &s_devices[oldest_idx];
}

void device_tracker_process(const ble_adv_data_t *adv)
{
    if (adv->rssi < RSSI_THRESHOLD) return;

    int64_t now = esp_timer_get_time() / 1000000; /* seconds */

    xSemaphoreTake(s_mutex, portMAX_DELAY);

    uint32_t fp = generate_fingerprint(adv);
    tracked_device_t *dev = find_by_fingerprint(fp);
    if (!dev) {
        dev = find_by_mac(adv->addr);
    }

    if (dev) {
        /* Update existing device */
        memcpy(dev->addr, adv->addr, 6);
        dev->addr_type = adv->addr_type;
        dev->last_seen = now;
        dev->rssi_filtered = kalman_update(&dev->rssi_filter, (float)adv->rssi);
        dev->distance = calc_distance(dev->rssi_filtered);

        /* Update classification if we got better data */
        device_type_t new_type = classify_device(adv);
        if (new_type != DEV_TYPE_UNKNOWN && dev->type == DEV_TYPE_UNKNOWN) {
            dev->type = new_type;
        }

        /* Update name if we got one */
        if (adv->name[0] != '\0' && dev->name[0] == '\0') {
            strncpy(dev->name, adv->name, MAX_NAME_LEN - 1);
        }

        /* Update manufacturer data */
        if (adv->has_manufacturer_data && dev->manufacturer_id == 0) {
            dev->manufacturer_id = adv->manufacturer_id;
            dev->apple_continuity_type = adv->apple_continuity_type;
        }

        /* Update fingerprint if we got a better one */
        if (fp != 2166136261u) {
            dev->fingerprint = fp;
        }

        /* Check dwell threshold */
        if (!dev->is_occupant && (now - dev->first_seen) >= DWELL_THRESHOLD_S) {
            dev->is_occupant = true;
            ESP_LOGI(TAG, "Device %02X:%02X:%02X:%02X:%02X:%02X (%s) marked as occupant",
                     dev->addr[0], dev->addr[1], dev->addr[2],
                     dev->addr[3], dev->addr[4], dev->addr[5],
                     device_type_str(dev->type));
        }
    } else {
        /* Add new device */
        dev = alloc_device();
        memset(dev, 0, sizeof(*dev));
        memcpy(dev->addr, adv->addr, 6);
        dev->addr_type = adv->addr_type;
        dev->fingerprint = fp;
        dev->type = classify_device(adv);
        dev->manufacturer_id = adv->manufacturer_id;
        dev->apple_continuity_type = adv->apple_continuity_type;
        memcpy(dev->service_uuids, adv->service_uuids,
               adv->num_service_uuids * sizeof(uint16_t));
        dev->num_service_uuids = adv->num_service_uuids;
        dev->appearance = adv->appearance;
        strncpy(dev->name, adv->name, MAX_NAME_LEN - 1);
        kalman_init(&dev->rssi_filter, 0.1f, 6.0f);
        dev->rssi_filtered = kalman_update(&dev->rssi_filter, (float)adv->rssi);
        dev->distance = calc_distance(dev->rssi_filtered);
        dev->first_seen = now;
        dev->last_seen = now;
        dev->is_occupant = false;
        dev->active = true;

        ESP_LOGD(TAG, "New device: %02X:%02X:%02X:%02X:%02X:%02X type=%s rssi=%d",
                 dev->addr[0], dev->addr[1], dev->addr[2],
                 dev->addr[3], dev->addr[4], dev->addr[5],
                 device_type_str(dev->type), adv->rssi);
    }

    xSemaphoreGive(s_mutex);
}

void device_tracker_prune(void)
{
    int64_t now = esp_timer_get_time() / 1000000;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; i < s_device_count; i++) {
        if (s_devices[i].active && (now - s_devices[i].last_seen) > ABSENCE_TIMEOUT_S) {
            ESP_LOGD(TAG, "Pruning device %02X:%02X:%02X:%02X:%02X:%02X",
                     s_devices[i].addr[0], s_devices[i].addr[1], s_devices[i].addr[2],
                     s_devices[i].addr[3], s_devices[i].addr[4], s_devices[i].addr[5]);
            s_devices[i].active = false;
        }
    }
    xSemaphoreGive(s_mutex);
}

const tracked_device_t *device_tracker_get_devices(int *count)
{
    /* Caller should take care not to modify. Lock is not held across call
       boundary — this is acceptable for read-only dashboard use. */
    *count = s_device_count;
    return s_devices;
}
