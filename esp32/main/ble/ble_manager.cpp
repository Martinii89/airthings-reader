#include "ble_manager.hpp"
#include "ble/misc.hpp"
#include "esp_err.h"

#include "esp_log.h"
#include "freertos/idf_additions.h"
#include "freertos/projdefs.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/ble.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

#include "helper.hpp"
#include <memory>
#include <mutex>
#include <optional>
#include <stdint.h>
#include <string.h>
#include <utility>

constexpr auto TAG = "BleManager";

static constexpr EventBits_t BLE_READY = BIT0;
static constexpr EventBits_t DEVICE_FOUND = BIT1;

ble::BleManager &ble::BleManager::instance() {
  static BleManager instance;
  return instance;
}

static void host_task(void *param) {
  ESP_LOGI(TAG, "host task start");
  nimble_port_run();
  nimble_port_freertos_deinit();
}

void ble::BleManager::init() {
  ble_events_ = xEventGroupCreate();
  ESP_ERROR_CHECK(nimble_port_init());
  ble_hs_cfg.sync_cb = on_sync_cb;

  nimble_port_freertos_init(host_task);
}

esp_err_t ble::BleManager::deinit() {
  int rc = nimble_port_stop();
  if (rc != 0) {
    ESP_LOGW(TAG, "nimble_port_stop failed: %d", rc);
    return ESP_FAIL;
  }

  esp_err_t err = nimble_port_deinit();
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "nimble_port_deinit failed: %s", esp_err_to_name(err));
    return err;
  }

  active_device_predicate_ = nullptr;
  found_device_.reset();
  devices_.clear();
  if (ble_events_) {
    vEventGroupDelete(ble_events_);
    ble_events_ = nullptr;
  }
  ESP_LOGI(TAG, "BLE host and controller stopped");
  return ESP_OK;
}

int ble::BleManager::wait_for_sync() {
  auto bits = xEventGroupWaitBits(ble_events_, BLE_READY, pdFALSE, pdFALSE,
                                  pdTICKS_TO_MS(1000));
  if (bits & BLE_READY) {
    return 0;
  }
  return 1;
}

ble::Device *ble::BleManager::find_device(
    std::function<bool(const ble::Advertisement &)> device_predicate,
    TickType_t timeout) {

  auto lock = std::scoped_lock(find_mutex_);

  active_device_predicate_ = device_predicate;

  start_scan();

  auto bits = xEventGroupWaitBits(ble_events_, DEVICE_FOUND, pdTRUE, pdFALSE,
                                  timeout);

  stop_scan();
  active_device_predicate_ = nullptr;

  if ((bits & DEVICE_FOUND) && found_device_) {
    auto &inserted = devices_.emplace_back(std::move(found_device_));
    return inserted.get();
  }

  // Timed out (or woke without a match): make sure a stale match from a
  // previous search can't leak into the next one.
  found_device_.reset();
  return nullptr;
}

void ble::BleManager::start_scan() {
  ESP_LOGI(TAG, "Start scan");
  ble_gap_disc_params disc_params = {};
  disc_params.passive = 1;
  disc_params.filter_duplicates = 1;

  ble_gap_disc(own_addr_type_, BLE_HS_FOREVER, &disc_params,
               on_gap_discovery_cb, this);
}

void ble::BleManager::stop_scan() {
  auto rc = ble_gap_disc_cancel();
  if (rc != 0) {
    ESP_LOGW(TAG, "Failed to stop device discovery");
  }
  ESP_LOGI(TAG, "Scan stopped");
}

void ble::BleManager::on_sync() {
  ESP_LOGI(TAG, "on sync");
  auto rc = ble_hs_util_ensure_addr(0);
  assert(rc == 0);
  ESP_LOGI(TAG, "ble_hs_util_ensure_addr: %i", rc);
  ESP_ERROR_CHECK(ble_hs_id_infer_auto(0, &own_addr_type_));

  xEventGroupSetBits(ble_events_, BLE_READY);
}

int ble::BleManager::on_gap_discovery(ble_gap_event *event) {
  ESP_LOGI(TAG, "on gap discovery");
  if (event->type != BLE_GAP_EVENT_DISC) {
    ESP_LOGW(TAG, "Wrong event received in on_gap_discovery");
    return 0;
  }

  if (!active_device_predicate_) {
    return 0;
  }

  ble::log_addr(&event->disc.addr);
  // ble::log_advertisement(&event->disc);

  const auto adv = Advertisement{&event->disc};
  if (active_device_predicate_(adv)) {
    ESP_LOGI(TAG, "Device predicate match");
    found_device_ =
        std::make_unique<ble::Device>(event->disc.addr, own_addr_type_);
    xEventGroupSetBits(ble_events_, DEVICE_FOUND);
  }

  return 0;
}
void ble::BleManager::on_sync_cb() {
  ESP_LOGI(TAG, "on sync cb");
  auto &self = ble::BleManager::instance();
  self.on_sync();
}

int ble::BleManager::on_gap_discovery_cb(ble_gap_event *event, void *arg) {
  ESP_LOGI(TAG, "on_gap_discovery_cb");
  return static_cast<BleManager *>(arg)->on_gap_discovery(event);
}

ble::Advertisement::Advertisement(const ble_gap_disc_desc *disc)
    : company_identifier(0) {
  memcpy(address, disc->addr.val, sizeof(address));
  ble_hs_adv_fields fields{};
  int rc = ble_hs_adv_parse_fields(&fields, disc->data, disc->length_data);
  if (rc != 0) {
    ESP_LOGW(TAG, "Failed to parse adv field");
    return;
  }
  if (fields.mfg_data_len >= 2) {
    this->company_identifier =
        (uint16_t)(fields.mfg_data[0] | (fields.mfg_data[1] << 8));
  }

  for (int i = 0; i < fields.num_uuids16; i++) {
    service_uuid.u16 = fields.uuids16[i];
    return;
  }

  for (int i = 0; i < fields.num_uuids32; i++) {
    service_uuid.u32 = fields.uuids32[i];
    return;
  }

  for (int i = 0; i < fields.num_uuids128; i++) {
    service_uuid.u128 = fields.uuids128[i];
    return;
  }
}
