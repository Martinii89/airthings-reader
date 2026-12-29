#pragma once

#include "ble/ble_manager.hpp"
#include "network/http_client.hpp"
#include "platform/reading_buffer.hpp"
#include "sensor/sensor_reading.hpp"
#include "wifi/wifi_manager.hpp"

class Application {
public:
  void run();

private:
  wifi::WifiManager wifi_;
  ble::BleManager &ble_ = ble::BleManager::instance();
  network::HttpClient http_;
  platform::ReadingBuffer buffer_;

  // BLE phase: scan, connect, read the current-values characteristic,
  // decode, disconnect. Runs with WiFi off; the caller deinitializes NimBLE
  // before starting WiFi (shared radio).
  bool read_sensor(sensor::Reading &out);

  // Re-POSTs buffered readings oldest-first until the buffer is empty or a
  // POST fails (remaining entries are kept for the next cycle).
  void drain_buffer(const char *api_url);

  // Enters deep sleep for CONFIG_WAVEPLUS_POLL_INTERVAL_MINUTES; the next
  // cycle starts as a fresh boot. Only returns if sleep setup fails.
  void sleep_until_next_cycle();
};
