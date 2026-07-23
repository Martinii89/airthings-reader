#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t  version;
    float    humidity_pct;
    uint16_t radon_st_avg_bq_m3;
    uint16_t radon_lt_avg_bq_m3;
    float    temperature_c;
    float    pressure_hpa;
    uint16_t co2_ppm;
    uint16_t voc_ppb;
} waveplus_reading_t;

// Initializes the NimBLE host/controller. Call once at boot, before
// ble_waveplus_read_once().
bool ble_waveplus_init(void);

// Scans for WAVEPLUS_MAC_ADDR, connects, reads the current-values
// characteristic, parses it into `out`, then disconnects.
// Returns true on success. Blocks until done or a timeout is hit.
bool ble_waveplus_read_once(waveplus_reading_t *out);
