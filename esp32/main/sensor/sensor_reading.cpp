#include "sensor_reading.hpp"

#include "esp_log.h"

#include <cstdio>
#include <cstring>

namespace {

constexpr auto TAG = "sensor";
constexpr size_t SENSOR_PAYLOAD_LEN = 20;

uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

} // namespace

int sensor::decode_sensor_data(const std::vector<uint8_t> &payload,
                               Reading *out) {
  if (payload.size() < SENSOR_PAYLOAD_LEN) {
    ESP_LOGW(TAG, "sensor data wrong size: expected: %u actual: %u",
             (unsigned)SENSOR_PAYLOAD_LEN, (unsigned)payload.size());
    return -1;
  }

  const uint8_t *b = payload.data();

  out->version = b[0];
  if (out->version != 1) {
    ESP_LOGW(TAG, "unsupported payload version: %u", out->version);
    return -2;
  }

  const uint8_t humidity_raw = b[1];
  // b[2], b[3] unused
  out->radon_sta = le16(b + 4);
  out->radon_lta = le16(b + 6);
  const uint16_t temperature_raw = le16(b + 8);
  const uint16_t pressure_raw = le16(b + 10);
  out->co2_ppm = le16(b + 12);
  out->voc_ppb = le16(b + 14);
  // b[16], b[18] unused

  out->humidity_pct = humidity_raw / 2.0;
  out->temperature_c = temperature_raw / 100.0;
  out->pressure_hpa = pressure_raw / 50.0;

  // Radon is valid only in 0..16383; anything above is the device's N/A
  // marker. Kept as a flag -- serialization emits null, never 0.
  out->radon_sta_valid = (out->radon_sta <= 16383);
  out->radon_lta_valid = (out->radon_lta <= 16383);

  return 0;
}

int sensor::reading_to_json(char *buf, size_t buf_len, const Reading &r,
                            const char *iso8601_utc) {
  char radon_sta[12];
  char radon_lta[12];

  if (r.radon_sta_valid) {
    snprintf(radon_sta, sizeof(radon_sta), "%u", r.radon_sta);
  } else {
    memcpy(radon_sta, "null", sizeof("null"));
  }
  if (r.radon_lta_valid) {
    snprintf(radon_lta, sizeof(radon_lta), "%u", r.radon_lta);
  } else {
    memcpy(radon_lta, "null", sizeof("null"));
  }

  // Field names match SensorReading.to_dict() in waveplus_common.models and
  // the dashboard's readingPayloadSchema exactly (strict schema).
  int n = snprintf(buf, buf_len,
                   "{\"timestamp\":\"%s\",\"humidity_pct\":%.1f,"
                   "\"radon_short_term_avg_bq_m3\":%s,"
                   "\"radon_long_term_avg_bq_m3\":%s,"
                   "\"temperature_c\":%.2f,\"pressure_hpa\":%.2f,"
                   "\"co2_ppm\":%u,\"voc_ppb\":%u}",
                   iso8601_utc, r.humidity_pct, radon_sta, radon_lta,
                   r.temperature_c, r.pressure_hpa, r.co2_ppm, r.voc_ppb);

  if (n < 0 || (size_t)n >= buf_len) {
    ESP_LOGE(TAG, "JSON buffer too small: need %d have %u", n,
             (unsigned)buf_len);
    return -1;
  }
  return n;
}
