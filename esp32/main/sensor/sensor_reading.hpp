#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sensor {

// Decoded Wave Plus "current values" payload.
//
// Radon validity follows the device contract: values above 16383 are the
// device's N/A marker. The valid flags must be honored when serializing --
// N/A is emitted as JSON null, never coerced to 0 (the dashboard preserves
// NULL end-to-end and the tray renders it as "n/a").
struct Reading {
  uint8_t version;
  uint16_t radon_sta; // Bq/m3, short-term average
  uint16_t radon_lta; // Bq/m3, long-term average
  bool radon_sta_valid;
  bool radon_lta_valid;
  double humidity_pct;
  double temperature_c;
  double pressure_hpa;
  uint16_t co2_ppm;
  uint16_t voc_ppb;
};

// Unpacks the 20-byte little-endian payload from GATT characteristic
// b42e2a68-ade7-11e4-89d3-123b93f75cba. Returns 0 on success, negative on
// wrong size (-1) or unsupported payload version (-2).
int decode_sensor_data(const std::vector<uint8_t> &payload, Reading *out);

// Serializes to the exact wire shape the dashboard's POST /api/readings
// expects (zod .strict() schema in dashboard/src/lib/schemas.ts -- unknown
// keys are rejected, so do not add fields here without changing the server).
//
// `iso8601_utc` must be an ISO-8601 UTC timestamp with a Z suffix
// (z.string().datetime()), e.g. "2026-07-23T20:05:00Z".
//
// Returns the number of bytes written (excluding NUL), or -1 if `buf` is
// too small.
int reading_to_json(char *buf, size_t buf_len, const Reading &reading,
                    const char *iso8601_utc);

} // namespace sensor
