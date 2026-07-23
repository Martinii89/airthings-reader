#pragma once

// ---------------------------------------------------------------------------
// Fill these in for your setup. Consider moving the secrets (WIFI_PASS,
// API_BEARER_TOKEN) into NVS or `idf.py menuconfig` -> a Kconfig.projbuild
// once this is working, rather than leaving them in source.
// ---------------------------------------------------------------------------

#define WIFI_SSID "your-ssid"
#define WIFI_PASS "your-wifi-password"

// Airthings Wave Plus BLE MAC address (public address). Find it with
// `nrfconnect` / `bluetoothctl scan` / your existing bleak-based reader.
#define WAVEPLUS_MAC_ADDR "AA:BB:CC:DD:EE:FF"

// Airthings Wave Plus GATT service/characteristic UUIDs.
// These are the commonly-published UUIDs for the "current sensor values"
// characteristic. Cross-check these against the UUIDs your waveplus_reader
// (bleak) project already uses successfully before trusting them here.
#define WAVEPLUS_SERVICE_UUID        "b42e1c08-ade7-11e4-89d3-123b93f75cba"
#define WAVEPLUS_CURRENT_VAL_UUID    "b42e2a68-ade7-11e4-89d3-123b93f75cba"

// Your HTTP API that ingests the measurements.
#define API_ENDPOINT_URL "https://your-service.example.com/api/measurements"
// Optional bearer token, leave empty string "" if you don't use one.
#define API_BEARER_TOKEN ""

// How often to wake up, read the sensor, and push a measurement (seconds).
#define POLL_INTERVAL_SEC (10 * 60)

// Timeouts
#define WIFI_CONNECT_TIMEOUT_MS   (15 * 1000)
#define BLE_SCAN_TIMEOUT_MS       (10 * 1000)
#define BLE_CONNECT_TIMEOUT_MS    (10 * 1000)
#define HTTP_TIMEOUT_MS           (10 * 1000)
