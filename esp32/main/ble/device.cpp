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

ble::Device::Device(ble_addr_t addr, uint8_t own_addr_type)
    : host_addr_type_(own_addr_type), device_addr_(addr)
// ,sync_handle_(xSemaphoreCreateBinary())
{}

esp_err_t ble::Device::connect(int timeout_ms) {

  std::scoped_lock lock(operation_mutex_);
  if (connection_handle.has_value()) {
    ESP_LOGW(TAG, "Tried to connect with a active connection_handle");
    return ESP_ERR_INVALID_STATE;
  }

  Operation op{Operation::Type::Connect};
  active_operation_ = &op;

  ble_gap_connect(
      host_addr_type_, &device_addr_, timeout_ms, nullptr,
      [](ble_gap_event *event, void *arg) {
        auto *self = static_cast<ble::Device *>(arg);
        self->on_gap_event(event);
        return 0;
      },
      this);

  if (op.wait_for_completion(timeout_ms) != ESP_OK) {
    ESP_LOGW(TAG, "Connection timeout");
  }
  connection_status = op.result;
  active_operation_ = nullptr;
  return connection_status;
}

esp_err_t ble::Device::disconnect(int timeout_ms) {
  std::scoped_lock lock(operation_mutex_);
  if (!connection_handle.has_value()) {
    ESP_LOGW(TAG, "Tried to disconnect without a connection_handle");
    return ESP_ERR_INVALID_STATE;
  }

  Operation op{Operation::Type::Disconnect};
  active_operation_ = &op;

  ble_gap_terminate(*connection_handle, BLE_ERR_REM_USER_CONN_TERM);

  if (op.wait_for_completion(timeout_ms) != ESP_OK) {
    ESP_LOGW(TAG, "Disconnect timeout");
  }

  active_operation_ = nullptr;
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

  Operation op{Operation::Type::DiscoverService};
  active_operation_ = &op;

  auto res = ble_gattc_disc_svc_by_uuid(
      *connection_handle, service_uuid.get(),
      [](uint16_t conn_handle, const ble_gatt_error *error,
         const ble_gatt_svc *service, void *arg) {
        auto *self = static_cast<ble::Device *>(arg);
        self->on_service_discovery(service, error);
        return 0;
      },
      this);

  if (res != ESP_OK) {
    ESP_LOGW(TAG, "ble_gattc_disc_svc_by_uuid failed: %i", res);
    return nullptr;
  }

  res = op.wait_for_completion(timeout_ms);

  if (res != ESP_OK) {
    ESP_LOGW(TAG, "discover_service: timeout");
  }

  active_operation_ = nullptr;
  for (auto &service : services_) {
    if (service_uuid == service.uuid) {
      return &service;
    }
  }

  return nullptr;
}

struct CharDiscoveryContext {
  ble::GattService *service;
  ble::Device *device;
};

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
  ESP_LOGI(TAG, "discover_service: %s", buf);

  Operation op{Operation::Type::DiscoverCharacteristic};
  active_operation_ = &op;

  auto ctx = CharDiscoveryContext{.service = service, .device = this};

  auto res = ble_gattc_disc_chrs_by_uuid(
      *connection_handle, service->start_handle, service->end_handle,
      characteristic_uuid.get(),
      [](uint16_t conn_handle, const ble_gatt_error *error,
         const ble_gatt_chr *chr, void *arg) {
        auto *ctx = static_cast<CharDiscoveryContext *>(arg);
        ctx->device->on_service_characteristic_discovery(ctx->service, chr,
                                                         error);
        return 0;
      },
      &ctx);

  if (res != ESP_OK) {
    ESP_LOGW(TAG, "ble_gattc_disc_chrs_by_uuid failed: %i", res);
    return nullptr;
  }

  res = op.wait_for_completion(timeout_ms);

  if (res != ESP_OK) {
    ESP_LOGW(TAG, "ble_gattc_disc_chrs_by_uuid: timeout");
  }

  active_operation_ = nullptr;
  for (const auto &characteristic : service->characteristics) {
    if (characteristic_uuid == characteristic.uuid) {
      return &characteristic;
    }
  }

  return nullptr;
}

struct ReadContext {
  std::vector<uint8_t> data;
  ble::Device *device;
};

std::optional<std::vector<uint8_t>>
ble::Device::read_characteristic(const ble::GattCharacteristic *characteristic,
                                 int timeout_ms) {

  std::scoped_lock lock(operation_mutex_);
  if ((characteristic->properties & BLE_GATT_CHR_F_READ) == 0) {
    // Characteristic is not readable
    ESP_LOGW(TAG, "Tried to read a unreasable char");
    return std::nullopt;
  }

  if (!connection_handle.has_value()) {
    ESP_LOGW(TAG, "Tried to read_characteristic without a connection_handle");
    return std::nullopt;
  }

  Operation op{Operation::Type::DiscoverCharacteristic};
  active_operation_ = &op;

  ReadContext ctx{.data = {}, .device = this};

  auto res = ble_gattc_read(
      *connection_handle, characteristic->val_handle,
      [](uint16_t conn_handle, const ble_gatt_error *error, ble_gatt_attr *attr,
         void *arg) {
        auto *ctx = static_cast<ReadContext *>(arg);
        auto size = OS_MBUF_PKTLEN(attr->om);
        ctx->data.resize(size);
        ESP_LOGI(TAG, "read size: %i", size);
        os_mbuf_copydata(attr->om, 0, ctx->data.size(), ctx->data.data());
        ctx->device->active_operation_->setComplete();
        return 0;
      },
      &ctx);

  if (res != ESP_OK) {
    ESP_LOGW(TAG, "ble_gattc_disc_chrs_by_uuid failed: %i", res);
    return std::nullopt;
  }

  res = op.wait_for_completion(timeout_ms);

  if (res != ESP_OK) {
    ESP_LOGW(TAG, "read_characteristic: timeout");
  }

  active_operation_ = nullptr;

  return std::move(ctx.data);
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
    if (active_operation_ &&
        active_operation_->type == Operation::Type::Connect) {
      active_operation_->setComplete();
    }
    break;
  case BLE_GAP_EVENT_DISCONNECT:
    on_disconnect(event->disconnect.reason, event->disconnect.conn);
    if (active_operation_ &&
        active_operation_->type == Operation::Type::Disconnect) {
      active_operation_->setComplete();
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

void ble::Device::on_service_discovery(const ble_gatt_svc *service,
                                       const ble_gatt_error *error) {

  if (error->status == BLE_HS_EDONE) {
    ESP_LOGI(TAG, "on_service_discovery: Done");
    if (active_operation_ &&
        active_operation_->type == Operation::Type::DiscoverService) {
      active_operation_->setComplete();
    }
    return;
  }

  if (error->status != 0 || service == nullptr) {
    ESP_LOGW(TAG,
             "Error or missing service in on_service_discovery: Error.status: "
             "%i, service-is-null: %s",
             error->status, service == nullptr ? "yes" : "no");
    active_operation_->setComplete(ESP_FAIL);
    return;
  }

  add_service(service);

  char buf[BLE_UUID_STR_LEN];
  ble_uuid_to_str((ble_uuid_t *)&service->uuid, buf);
  ESP_LOGI(TAG, "Discovered service: %s", buf);
  // ESP_LOGI(TAG, "service: %s", buf);
  // print_uuid((ble_uuid_t *)&service->uuid);
}

void ble::Device::on_service_characteristic_discovery(
    ble::GattService *service, const ble_gatt_chr *chr,
    const ble_gatt_error *error) {
  if (error->status == BLE_HS_EDONE) {
    ESP_LOGI(TAG, "on_service_characteristic_discovery: Done");
    if (active_operation_ &&
        active_operation_->type == Operation::Type::DiscoverCharacteristic) {
      active_operation_->setComplete();
    }
    return;
  }

  if (error->status != 0 || chr == nullptr) {
    ESP_LOGW(TAG,
             "Error or missing chr in on_service_characteristic_discovery: "
             "Error.status: "
             "%i, chr-is-null: %s",
             error->status, chr == nullptr ? "yes" : "no");
    active_operation_->setComplete(ESP_FAIL);
    return;
  }

  for (auto &srv_char : service->characteristics) {
    if (ble_uuid_cmp(&srv_char.uuid.u, &chr->uuid.u) == 0) {
      return;
    }
  }
  service->characteristics.emplace_back(GattCharacteristic{chr});
}

// Operation

ble::Device::Operation::Operation(Operation::Type type)
    : type(type), completion(xSemaphoreCreateBinary()) {}

ble::Device::Operation::~Operation() { vSemaphoreDelete(completion); }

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
