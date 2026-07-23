#pragma once

#include "ble/uuid.hpp"
#include "esp_err.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "nimble/ble.h"
#include <cstdint>
#include <functional>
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
  // Every public method below runs synchronously on top of an
  // asynchronous NimBLE callback: it kicks off a request, blocks on
  // `current_op_`'s semaphore, and returns. Two lifetime rules keep that
  // safe:
  //
  //  1. `current_op_` is a member (not stack-local), so a callback that
  //     fires after we've already given up waiting on it can never
  //     dereference freed memory.
  //  2. Every request that owns a heap-allocated NimBLE callback context
  //     (GATT discovery/read) tags it with the generation that was
  //     active when the request was submitted. If that generation no
  //     longer matches `current_op_.generation` by the time the
  //     callback fires, we know the synchronous caller has already
  //     moved on (timed out) and we must not signal completion or touch
  //     any buffer a *different* in-flight call might now own.
  struct Operation {
    enum class Type {
      Connect,
      Disconnect,
      DiscoverService,
      DiscoverCharacteristic,
      Read,
      Write,
    };

    Operation();
    ~Operation();

    Operation(const Operation &) = delete;
    Operation &operator=(const Operation &) = delete;
    Operation(Operation &&) = delete;
    Operation &operator=(Operation &&) = delete;

    /** Reset and (re)arm this operation for reuse. */
    void start(Type type, uint32_t generation);

    esp_err_t wait_for_completion(int timeout_ms);
    void setComplete(esp_err_t result = ESP_OK);

    Type type = Type::Connect;
    uint32_t generation = 0;
    esp_err_t result = ESP_FAIL;

    SemaphoreHandle_t completion;
  };

  std::mutex operation_mutex_;
  Operation current_op_;
  uint32_t next_generation_ = 0;

  uint8_t host_addr_type_;
  ble_addr_t device_addr_;

  int connection_status = ESP_FAIL;
  std::optional<uint16_t> connection_handle;

  std::vector<GattService> services_;

  // Scratch space for an in-flight read_characteristic() call. Only
  // written by on_characteristic_read() when its generation is current.
  std::vector<uint8_t> pending_read_data_;
  bool pending_read_ok_ = false;

  void add_service(const ble_gatt_svc *srv);

  /**
   * Runs one request/wait cycle: arms current_op_, calls `initiate`
   * (which should kick off the NimBLE call and return its immediate
   * result), then blocks until either it completes or `timeout_ms`
   * elapses. `initiate` receives the generation tag it should stamp
   * onto any callback context it heap-allocates.
   */
  esp_err_t
  run_operation(Operation::Type type, int timeout_ms,
                const std::function<esp_err_t(uint32_t generation)> &initiate);

  void on_gap_event(ble_gap_event *event);
  void on_connect(int status, uint16_t conn_handle);
  void on_disconnect(int reason, const ble_gap_conn_desc &conn_desc);

  // These return true once NimBLE will not invoke this callback again
  // for the request it belongs to (i.e. the caller-owned context can be
  // freed).
  bool on_service_discovery(const ble_gatt_svc *service,
                            const ble_gatt_error *error, uint32_t generation);
  bool on_service_characteristic_discovery(ble::GattService *service,
                                           const ble_gatt_chr *chr,
                                           const ble_gatt_error *error,
                                           uint32_t generation);

  void on_characteristic_read(ble_gatt_attr *attr, const ble_gatt_error *error,
                              uint32_t generation);
};
} // namespace ble
