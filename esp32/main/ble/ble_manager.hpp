#pragma once

#include "ble/device.hpp"
#include "freertos/idf_additions.h"
#include "host/ble_gap.h"
#include "portmacro.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>
namespace ble {

struct Advertisement {

  Advertisement(const ble_gap_disc_desc *disc);

  uint8_t address[6];
  ble_uuid_any_t service_uuid;
  uint16_t company_identifier;
};

// BleManager is a singleton
class BleManager {
public:
  static BleManager &instance();
  void init();
  esp_err_t deinit();
  int wait_for_sync();

  ble::Device *
  find_device(std::function<bool(const ble::Advertisement &)> device_predicate,
              TickType_t timeout);

private:
  EventGroupHandle_t ble_events_{};
  uint8_t own_addr_type_{};

  std::function<bool(const ble::Advertisement &)> active_device_predicate_;
  std::unique_ptr<ble::Device> found_device_;
  std::mutex find_mutex_;

  std::vector<std::unique_ptr<Device>> devices_;

  void start_scan();
  void stop_scan();

  // Internal instance callbacks called from nimble static callbacks
  void on_sync();
  int on_gap_discovery(ble_gap_event *event);

  // Nimble static callbacks
  static void on_sync_cb();
  static int on_gap_discovery_cb(ble_gap_event *, void *arg);
};
} // namespace ble