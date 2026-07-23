#include "device.hpp"
#include "ble/misc.hpp"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/idf_additions.h"
#include "freertos/projdefs.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_uuid.h"
#include "os/os_mbuf.h"
#include <cstdint>
#include <mutex>
#include <optional>
#include <sys/types.h>
#include <vector>

constexpr auto BLE_CONNECT_TIMEOUT_MS = 10'000;
constexpr auto TAG = "ble::Device";

// Heap-allocated, per-submission context for GATT discovery/read calls.
// Unlike the GAP callback (registered once for the life of a connection),
// each of these is registered for exactly one NimBLE call, so it's safe to
// give it its own allocation and free it from whichever callback
// invocation turns out to be the terminal one. That means it can never
// dangle (unlike a stack-local context tied to the synchronous wrapper's
// call frame), and its `generation` field is frozen at submission time, so
// staleness checks against `current_op_.generation` are meaningful even if
// `current_op_` has since been reused for a different request.
struct GattOpContext {
  ble::Device *device;
  uint32_t generation;
  ble::GattService *service = nullptr;
};

ble::Device::Device(ble_addr_t addr, uint8_t own_addr_type)
    : host_addr_type_(own_addr_type), device_addr_(addr)
// ,sync_handle_(xSemaphoreCreateBinary())
{}

esp_err_t ble::Device::run_operation(
    Operation::Type type, int timeout_ms,
    const std::function<esp_err_t(uint32_t generation)> &initiate) {
  current_op_.start(type, ++next_generation_);

  if (auto res = initiate(current_op_.generation); res != ESP_OK) {
    ESP_LOGW(TAG, "Failed to start operation type=%i: %i", (int)type, res);
    return res;
  }

  auto res = current_op_.wait_for_completion(timeout_ms);
  if (res != ESP_OK) {
    ESP_LOGW(TAG, "Operation type=%i timed out", (int)type);
    return res;
  }
  return current_op_.result;
}

esp_err_t ble::Device::connect(int timeout_ms) {

  std::scoped_lock lock(operation_mutex_);
  if (connection_handle.has_value()) {
    ESP_LOGW(TAG, "Tried to connect with a active connection_handle");
    return ESP_ERR_INVALID_STATE;
  }

  auto res = run_operation(
      Operation::Type::Connect, timeout_ms, [&](uint32_t /*generation*/) {
        return ble_gap_connect(
            host_addr_type_, &device_addr_, timeout_ms, nullptr,
            [](ble_gap_event *event, void *arg) {
              static_cast<ble::Device *>(arg)->on_gap_event(event);
              return 0;
            },
            this);
      });

  if (res == ESP_ERR_TIMEOUT) {
    // Our wait gave up, but the connect attempt is likely still live on
    // the NimBLE host and will eventually call on_gap_event with a
    // BLE_GAP_EVENT_CONNECT we're no longer waiting for. Cancel it and
    // drain that event so it can't land on top of whatever operation we
    // run next (current_op_.type would still read Connect at that
    // point, so an unrelated late completion could otherwise be
    // misread as belonging to a subsequent connect() call).
    ble_gap_conn_cancel();
    current_op_.wait_for_completion(500);
    connection_status = ESP_ERR_TIMEOUT;
    return connection_status;
  }

  // on_connect() already recorded the real outcome (from
  // event->connect.status) into connection_status when the GAP event
  // came in -- nothing to overwrite it with here.
  return connection_status;
}

esp_err_t ble::Device::disconnect(int timeout_ms) {
  std::scoped_lock lock(operation_mutex_);
  if (!connection_handle.has_value()) {
    ESP_LOGW(TAG, "Tried to disconnect without a connection_handle");
    return ESP_ERR_INVALID_STATE;
  }

  run_operation(Operation::Type::Disconnect, timeout_ms,
                [&](uint32_t /*generation*/) {
                  return ble_gap_terminate(*connection_handle,
                                           BLE_ERR_REM_USER_CONN_TERM);
                });

  return connection_handle.has_value() ? ESP_FAIL : ESP_OK;
}

ble::GattService *
ble::Device::discover_service(const ble::Uuid128 &service_uuid,
                              int timeout_ms) {

  std::scoped_lock lock(operation_mutex_);
  if (!connection_handle.has_value()) {
    ESP_LOGW(TAG, "Tried to discover_service without a connection_handle");
    return nullptr;
  }
  char buf[BLE_UUID_STR_LEN];
  ble_uuid_to_str(service_uuid.get(), buf);
  ESP_LOGI(TAG, "discover_service: %s", buf);

  (void)run_operation(
      Operation::Type::DiscoverService, timeout_ms, [&](uint32_t generation) {
        auto *ctx = new GattOpContext{this, generation};
        auto res = ble_gattc_disc_svc_by_uuid(
            *connection_handle, service_uuid.get(),
            [](uint16_t conn_handle, const ble_gatt_error *error,
               const ble_gatt_svc *service, void *arg) {
              auto *ctx = static_cast<GattOpContext *>(arg);
              bool done = ctx->device->on_service_discovery(service, error,
                                                            ctx->generation);
              if (done) {
                delete ctx;
              }
              return 0;
            },
            ctx);
        if (res != ESP_OK) {
          delete ctx;
        }
        return res;
      });

  for (auto &service : services_) {
    if (service_uuid == service.uuid) {
      return &service;
    }
  }

  return nullptr;
}

const ble::GattCharacteristic *
ble::Device::discover_characteristic(ble::GattService *service,
                                     const ble::Uuid128 &characteristic_uuid,
                                     int timeout_ms) {
  std::scoped_lock lock(operation_mutex_);
  if (!connection_handle.has_value()) {
    ESP_LOGW(TAG,
             "Tried to discover_characteristic without a connection_handle");
    return nullptr;
  }
  char buf[BLE_UUID_STR_LEN];
  ble_uuid_to_str(characteristic_uuid.get(), buf);
  ESP_LOGI(TAG, "discover_characteristic: %s", buf);

  (void)run_operation(
      Operation::Type::DiscoverCharacteristic, timeout_ms,
      [&](uint32_t generation) {
        auto *ctx = new GattOpContext{this, generation, service};
        auto res = ble_gattc_disc_chrs_by_uuid(
            *connection_handle, service->start_handle, service->end_handle,
            characteristic_uuid.get(),
            [](uint16_t conn_handle, const ble_gatt_error *error,
               const ble_gatt_chr *chr, void *arg) {
              auto *ctx = static_cast<GattOpContext *>(arg);
              bool done = ctx->device->on_service_characteristic_discovery(
                  ctx->service, chr, error, ctx->generation);
              if (done) {
                delete ctx;
              }
              return 0;
            },
            ctx);
        if (res != ESP_OK) {
          delete ctx;
        }
        return res;
      });

  for (const auto &characteristic : service->characteristics) {
    if (characteristic_uuid == characteristic.uuid) {
      return &characteristic;
    }
  }

  return nullptr;
}

std::optional<std::vector<uint8_t>>
ble::Device::read_characteristic(const ble::GattCharacteristic *characteristic,
                                 int timeout_ms) {

  std::scoped_lock lock(operation_mutex_);
  if ((characteristic->properties & BLE_GATT_CHR_F_READ) == 0) {
    // Characteristic is not readable
    ESP_LOGW(TAG, "Tried to read an unreadable characteristic");
    return std::nullopt;
  }

  if (!connection_handle.has_value()) {
    ESP_LOGW(TAG, "Tried to read_characteristic without a connection_handle");
    return std::nullopt;
  }

  pending_read_ok_ = false;
  pending_read_data_.clear();

  run_operation(Operation::Type::Read, timeout_ms, [&](uint32_t generation) {
    auto *ctx = new GattOpContext{this, generation};
    auto res = ble_gattc_read(
        *connection_handle, characteristic->val_handle,
        [](uint16_t conn_handle, const ble_gatt_error *error,
           ble_gatt_attr *attr, void *arg) {
          auto *ctx = static_cast<GattOpContext *>(arg);
          ctx->device->on_characteristic_read(attr, error, ctx->generation);
          delete ctx; // ble_gattc_read only ever calls back once
          return 0;
        },
        ctx);
    if (res != ESP_OK) {
      delete ctx;
    }
    return res;
  });

  if (!pending_read_ok_) {
    return std::nullopt;
  }

  return std::move(pending_read_data_);
}

void ble::Device::add_service(const ble_gatt_svc *srv) {
  for (const auto &known_service : services_) {
    if (ble_uuid_cmp(&known_service.uuid.u, &srv->uuid.u) == 0) {
      return;
    }
  }
  services_.emplace_back(GattService{srv});
}

void ble::Device::on_gap_event(ble_gap_event *event) {
  ESP_LOGI(TAG, "Got GAP event type %d", event->type);
  switch (event->type) {
  case BLE_GAP_EVENT_CONNECT:
    on_connect(event->connect.status, event->connect.conn_handle);
    if (current_op_.type == Operation::Type::Connect) {
      current_op_.setComplete();
    }
    break;
  case BLE_GAP_EVENT_DISCONNECT:
    on_disconnect(event->disconnect.reason, event->disconnect.conn);
    if (current_op_.type == Operation::Type::Disconnect) {
      current_op_.setComplete();
    }
    break;
  default:
    ESP_LOGD(TAG, "Ignoring GAP event type %d", event->type);
  }
}

void ble::Device::on_connect(int status, uint16_t conn_handle) {
  this->connection_status = status;
  if (status != 0) {
    connection_handle = std::nullopt;
    ESP_LOGW(TAG, "on_connected: status != 0 (%i)", status);
    return;
  }

  this->connection_handle = conn_handle;

  ESP_LOGI(TAG, "Device connected: status: %i", this->connection_status);
}

void ble::Device::on_disconnect(int reason,
                                const ble_gap_conn_desc &conn_desc) {
  ESP_LOGI(TAG, "Disconnected");
  connection_status = ESP_FAIL;
  connection_handle = std::nullopt;
}

bool ble::Device::on_service_discovery(const ble_gatt_svc *service,
                                       const ble_gatt_error *error,
                                       uint32_t generation) {
  bool current = generation == current_op_.generation;

  if (error->status == BLE_HS_EDONE) {
    ESP_LOGI(TAG, "on_service_discovery: Done");
    if (current && current_op_.type == Operation::Type::DiscoverService) {
      current_op_.setComplete();
    }
    return true; // terminal -- caller frees the context
  }

  if (error->status != 0 || service == nullptr) {
    ESP_LOGW(TAG,
             "Error or missing service in on_service_discovery: Error.status: "
             "%i, service-is-null: %s",
             error->status, service == nullptr ? "yes" : "no");
    if (current && current_op_.type == Operation::Type::DiscoverService) {
      current_op_.setComplete(ESP_FAIL);
    }
    return true; // terminal -- caller frees the context
  }

  // Record the service even if this call has already timed out from the
  // synchronous caller's point of view -- it's harmless bookkeeping
  // (add_service() de-dupes) and means a subsequent retry benefits from
  // it. Only the completion signal above needs to be gated on staleness.
  add_service(service);

  char buf[BLE_UUID_STR_LEN];
  ble_uuid_to_str((ble_uuid_t *)&service->uuid, buf);
  ESP_LOGI(TAG, "Discovered service: %s", buf);
  return false; // more events expected
}

bool ble::Device::on_service_characteristic_discovery(
    ble::GattService *service, const ble_gatt_chr *chr,
    const ble_gatt_error *error, uint32_t generation) {
  bool current = generation == current_op_.generation;

  if (error->status == BLE_HS_EDONE) {
    ESP_LOGI(TAG, "on_service_characteristic_discovery: Done");
    if (current &&
        current_op_.type == Operation::Type::DiscoverCharacteristic) {
      current_op_.setComplete();
    }
    return true;
  }

  if (error->status != 0 || chr == nullptr) {
    ESP_LOGW(TAG,
             "Error or missing chr in on_service_characteristic_discovery: "
             "Error.status: "
             "%i, chr-is-null: %s",
             error->status, chr == nullptr ? "yes" : "no");
    if (current &&
        current_op_.type == Operation::Type::DiscoverCharacteristic) {
      current_op_.setComplete(ESP_FAIL);
    }
    return true;
  }

  for (auto &srv_char : service->characteristics) {
    if (ble_uuid_cmp(&srv_char.uuid.u, &chr->uuid.u) == 0) {
      return false;
    }
  }
  service->characteristics.emplace_back(GattCharacteristic{chr});
  return false;
}

void ble::Device::on_characteristic_read(ble_gatt_attr *attr,
                                         const ble_gatt_error *error,
                                         uint32_t generation) {
  bool current = generation == current_op_.generation &&
                 current_op_.type == Operation::Type::Read;

  if (error->status != 0 || attr == nullptr) {
    ESP_LOGW(TAG, "Error reading characteristic: status: %i", error->status);
    if (current) {
      current_op_.setComplete(ESP_FAIL);
    }
    return;
  }

  if (!current) {
    // We've already given up waiting on this read; the shared read
    // buffer may belong to a different in-flight call by now, so don't
    // touch it.
    ESP_LOGD(TAG, "Ignoring stale characteristic read completion");
    return;
  }

  auto size = OS_MBUF_PKTLEN(attr->om);
  pending_read_data_.resize(size);
  ESP_LOGI(TAG, "read size: %i", size);
  os_mbuf_copydata(attr->om, 0, pending_read_data_.size(),
                   pending_read_data_.data());

  pending_read_ok_ = true;
  current_op_.setComplete(ESP_OK);
}

// Operation

ble::Device::Operation::Operation() : completion(xSemaphoreCreateBinary()) {}

ble::Device::Operation::~Operation() { vSemaphoreDelete(completion); }

void ble::Device::Operation::start(Type type, uint32_t generation) {
  this->type = type;
  this->generation = generation;
  this->result = ESP_FAIL;
  // Defensively drop any leftover "give" from a completion that arrived
  // after we'd already stopped waiting on the previous use of this
  // Operation -- otherwise the next wait_for_completion() could return
  // immediately on a signal meant for a different request.
  xSemaphoreTake(completion, 0);
}

esp_err_t ble::Device::Operation::wait_for_completion(int timeout_ms) {
  if (xSemaphoreTake(completion, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
    ESP_LOGW(TAG, "Completion timeout: %i", (int)type);
    result = ESP_ERR_TIMEOUT;
  }
  return result;
}

void ble::Device::Operation::setComplete(esp_err_t result) {
  this->result = result;
  xSemaphoreGive(completion);
}

// GattService

ble::GattService::GattService(const ble_gatt_svc *svc)
    : start_handle(svc->start_handle), end_handle(svc->end_handle),
      uuid(svc->uuid) {}

ble::GattCharacteristic::GattCharacteristic(const ble_gatt_chr *chr)
    : def_handle(chr->def_handle), val_handle(chr->val_handle),
      properties(chr->properties), uuid(chr->uuid) {}
