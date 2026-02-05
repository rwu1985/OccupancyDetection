#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "kalman.h"

#define MAX_DEVICES         64
#define MAX_NAME_LEN        32
#define MAX_SERVICE_UUIDS   8
#define DWELL_THRESHOLD_S   120
#define ABSENCE_TIMEOUT_S   180
#define RSSI_THRESHOLD      (-85)
#define TX_POWER_REF        (-50.0f)
#define PATH_LOSS_EXPONENT  2.5f

typedef enum {
    DEV_TYPE_UNKNOWN = 0,
    DEV_TYPE_PHONE,
    DEV_TYPE_COMPUTER,
    DEV_TYPE_WATCH,
    DEV_TYPE_EARBUDS,
    DEV_TYPE_FITNESS_TRACKER,
    DEV_TYPE_TABLET,
    DEV_TYPE_BEACON,
    DEV_TYPE_HID,
    DEV_TYPE_OTHER,
} device_type_t;

typedef struct {
    uint8_t addr[6];
    uint8_t addr_type;
    uint32_t fingerprint;
    device_type_t type;
    uint16_t manufacturer_id;
    uint8_t apple_continuity_type;
    uint16_t service_uuids[MAX_SERVICE_UUIDS];
    uint8_t num_service_uuids;
    uint16_t appearance;
    char name[MAX_NAME_LEN];
    kalman_state_t rssi_filter;
    float rssi_filtered;
    float distance;
    int64_t first_seen;
    int64_t last_seen;
    bool is_occupant;
    bool active;
} tracked_device_t;

/** Data parsed from a BLE advertisement, passed via queue from scanner. */
typedef struct {
    uint8_t addr[6];
    uint8_t addr_type;
    int rssi;
    uint16_t manufacturer_id;
    uint8_t *manufacturer_data;
    uint8_t manufacturer_data_len;
    uint16_t service_uuids[MAX_SERVICE_UUIDS];
    uint8_t num_service_uuids;
    uint16_t appearance;
    char name[MAX_NAME_LEN];
    bool has_manufacturer_data;
    bool has_appearance;
    uint8_t apple_continuity_type;
} ble_adv_data_t;

/**
 * Initialize the device tracker.
 */
void device_tracker_init(void);

/**
 * Process a parsed BLE advertisement. Updates or adds the device.
 */
void device_tracker_process(const ble_adv_data_t *adv);

/**
 * Remove devices not seen within ABSENCE_TIMEOUT_S.
 */
void device_tracker_prune(void);

/**
 * Get pointer to device array and current count.
 * Caller must not modify the array.
 */
const tracked_device_t *device_tracker_get_devices(int *count);

/**
 * Get the device type as a human-readable string.
 */
const char *device_type_str(device_type_t type);
