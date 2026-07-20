#pragma once

#include "ble/uuid.hpp"
#include "esp_err.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "nimble/ble.h"
#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

namespace ble {

struct GattCharacteristic {
  GattCharacteristic(const ble_gatt_chr *chr);

  /** The handle of the GATT characteristic definition. */
  uint16_t def_handle;

  /** The handle of the GATT characteristic value. */
  uint16_t val_handle;

  /** The properties of the GATT characteristic. */
  uint8_t properties;

  /** The UUID of the GATT characteristic. */
  ble_uuid_any_t uuid;
};

struct GattService {

  GattService(const ble_gatt_svc *svc);

  /** The start handle of the GATT service. */
  uint16_t start_handle;

  /** The end handle of the GATT service. */
  uint16_t end_handle;

  /** The UUID of the GATT service. */
  ble_uuid_any_t uuid;

  // Discovered characteristics
  std::vector<GattCharacteristic> characteristics;
};

class Device {
public:
  explicit Device(ble_addr_t addr, uint8_t own_addr_type);
  esp_err_t connect(int timeout_ms);
  esp_err_t disconnect(int timeout_ms);

  ble::GattService *discover_service(const ble::Uuid128 &service_uuid,
                                     int timeout_ms);

  const ble::GattCharacteristic *
  discover_characteristic(ble::GattService *service,
                          const ble::Uuid128 &characteristic_uuid,
                          int timeout_ms);

  std::optional<std::vector<uint8_t>>
  read_characteristic(const ble::GattCharacteristic *characteristic,
                      int timeout_ms);

private:
  struct Operation {

    enum class Type {
      Connect,
      Disconnect,
      DiscoverService,
      DiscoverCharacteristic,
      CharacteristicReadValue,
      Read,
      Write,
    };

    Operation(Operation::Type type);
    ~Operation();

    Operation(const Operation &) = delete;
    Operation &operator=(const Operation &) = delete;
    Operation(Operation &&) = delete;
    Operation &operator=(Operation &&) = delete;

    esp_err_t wait_for_completion(int timeout_ms);
    void setComplete(esp_err_t result = ESP_OK);

    Type type;
    esp_err_t result = ESP_FAIL;

    SemaphoreHandle_t completion;
  };

  std::mutex operation_mutex_;
  Operation *active_operation_ = nullptr;

  uint8_t host_addr_type_;
  ble_addr_t device_addr_;

  int connection_status = ESP_FAIL;
  std::optional<uint16_t> connection_handle;

  std::vector<GattService> services_;

  void add_service(const ble_gatt_svc *srv);

  void on_gap_event(ble_gap_event *event);
  void on_connect(int status, uint16_t conn_handle);
  void on_disconnect(int reason, const ble_gap_conn_desc &conn_desc);
  void on_service_discovery(const ble_gatt_svc *service,
                            const ble_gatt_error *error);
  void on_service_characteristic_discovery(ble::GattService *service,
                                           const ble_gatt_chr *chr,
                                           const ble_gatt_error *error);
};
} // namespace ble