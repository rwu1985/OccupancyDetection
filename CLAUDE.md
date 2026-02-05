# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

BLE Occupancy Detection System for ESP32-S3-Korvo. Passively scans BLE advertisements to fingerprint personal devices (phones, watches, earbuds) and estimate room occupancy. Serves a real-time web dashboard over WiFi.

**Target hardware**: ESP32-S3-Korvo (dual-core Xtensa LX7, 512KB SRAM, WiFi + BLE 5.0)

## Build System

This is an ESP-IDF project (not PlatformIO/Arduino).

```bash
# Configure (interactive menuconfig)
idf.py menuconfig

# Build
idf.py build

# Flash and monitor
idf.py -p /dev/cu.usbserial-* flash monitor

# Clean build
idf.py fullclean && idf.py build
```

Required ESP-IDF components: `bt`, `esp_http_server`, `mdns`, `spiffs`, `cJSON`.

Enable `CONFIG_HTTPD_WS_SUPPORT` in sdkconfig for WebSocket support.

## Architecture

```
Core 1: BLE Scanner Task
    ↓ (FreeRTOS queue)
Core 0: Device Processing
    ├── Fingerprint Engine (classify + track devices)
    ├── Occupancy Estimator (dwell time + multiplicity correction)
    ├── HTTP/WebSocket Server (dashboard + REST API)
    └── mDNS (http://occupancy.local)
```

### Key Processing Pipeline

1. Passive BLE scan via `esp_gap_ble_api.h` → callback per advertisement
2. Extract manufacturer data (AD 0xFF), service UUIDs (AD 0x03), appearance (AD 0x19), name (AD 0x09)
3. Classify device type: appearance > service UUID > manufacturer+message type > name pattern
4. Generate fingerprint ID from fields that persist across MAC rotation
5. Kalman-filter RSSI, compute distance via log-distance path loss model
6. Track dwell time; mark as occupant when threshold exceeded
7. Prune stale devices on absence timeout
8. Estimate occupancy: occupant device count / multiplicity factor
9. Push updates via WebSocket broadcast + REST `/api/devices` endpoint

### Device Classification

Manufacturer IDs: Apple `0x004C`, Microsoft `0x0006`, Samsung `0x0075`, Google `0x00E0`.

Apple Continuity subtypes (byte after company ID): `0x07` AirPods/Beats, `0x0F` iPhone Nearby Info, `0x10` Find My, `0x0A` Apple Watch, `0x0D` hotspot tethering.

GAP appearance category (bits 15-6 of 16-bit value): 64=phone, 128=computer, 192=watch, 832=heart rate sensor, 960=HID.

Service UUIDs: `0x180D` heart rate (fitness tracker), `0x1812` HID, `0x180E` phone, `0xFEAA` Eddystone beacon.

### MAC Randomization Handling

Randomized MACs have second hex char in {2, 6, A, E} (locally-administered bit set). iOS rotates every ~15-20 min; Android 10+ rarely advertises passively; Windows rotates every ~960s.

Track across rotations using persistent fields: manufacturer ID, service UUID set, Apple Continuity type, RSSI pattern, advertising interval. Address-carryover algorithm links old/new MACs when payloads briefly overlap during rotation.

Devices that never randomize (reliable anchors): Fitbit, Apple TV, smart TVs, wireless headphones, BLE beacons.

### Tuning Parameters

| Parameter | Default | Notes |
|-----------|---------|-------|
| Scan interval | 0x50 (50ms) | N × 0.625ms |
| Scan window | 0x30 (30ms) | ~60% duty cycle |
| Dwell threshold | 120s | Filter transients |
| Absence timeout | 180s | Handle signal dropouts |
| RSSI threshold | -85 dBm | Ignore distant devices |
| Multiplicity factor | 1.6 | Devices per person (adjustable) |
| Kalman R | 6.0 | Measurement noise covariance |
| Kalman Q | 0.1 | Process noise covariance |
| WebSocket push interval | 2s | Dashboard update rate |
| TxPower reference | -50 dBm | RSSI at 1m, varies by device |
| Path loss exponent | 2.5 | Indoor with some obstruction |

### RSSI Zones

| Zone | RSSI | Distance |
|------|------|----------|
| Immediate | > -50 dBm | < 0.6m |
| Near | -50 to -77 dBm | 1-8m |
| Far | < -77 dBm | > 10m |

## Web Dashboard

HTML/CSS/JS embedded in firmware via `EMBED_TXTFILES` in CMakeLists.txt. Served by `esp_http_server`. Real-time updates via WebSocket at `/ws`. Device list and occupancy data via REST at `/api/devices`. Discoverable via mDNS at `http://occupancy.local`.

## Reference Projects

- **ESPresense** — fingerprint-based tracking, IRK enrollment, 1Euro RSSI filter, MQTT/Home Assistant
- **ESP32-Paxcounter** — anonymous headcount from WiFi probes + BLE, LoRaWAN support
- **BLEcker** — web config, MQTT presence, OTA updates

## ESP-IDF Notes

- Release Classic BT memory with `esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT)` to save ~54KB RAM
- BLE stack uses 40-70KB; plan data structures within remaining SRAM budget
- Use `esp_ble_resolve_adv_data_by_type()` to parse specific AD fields from raw advertisement
- Dual-core task pinning: pin BLE scanner to Core 1, WiFi/HTTP to Core 0
