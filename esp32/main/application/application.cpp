#include "application.hpp"
#include "ble/ble_manager.hpp"
#include "ble/uuid.hpp"
#include "esp_err.h"
#include "esp_log.h"
#include "host/ble_uuid.h"
#include "platform/system_init.hpp"

#include "portmacro.h"
#include "sdkconfig.h"
#include "wifi/wifi_manager.hpp"
#include <vector>

constexpr auto TAG = "Application";

constexpr uint16_t airthings_company_identifier = 0x0334;

// GATT service that exposes the current value char
constexpr auto current_values_service_uuid =
    ble::Uuid128("b42e1c08-ade7-11e4-89d3-123b93f75cba");

// GATT characteristic UUID that exposes the current sensor values
constexpr auto current_values_char_uuid =
    ble::Uuid128("b42e2a68-ade7-11e4-89d3-123b93f75cba");

const auto SENSOR_PAYLOAD_LEN = 20;

typedef struct {
  uint8_t version;
  uint8_t humidity_raw;
  uint16_t radon_sta;
  uint16_t radon_lta;
  uint16_t temperature_raw;
  uint16_t pressure_raw;
  uint16_t co2;
  uint16_t voc;
  // decoded/derived fields
  double humidity_pct;
  double temperature_c;
  double pressure_hpa;
  bool radon_sta_valid;
  bool radon_lta_valid;
  int radon_sta_val;
  int radon_lta_val;
} sensor_reading;

static uint16_t le16(const uint8_t *p) {
  return (uint16_t)(p[0] | (p[1] << 8));
}

static int decode_sensor_data(const std::vector<uint8_t> &read_result,
                              sensor_reading *out) {
  if (read_result.size() < SENSOR_PAYLOAD_LEN) {
    ESP_LOGW(TAG, "sensor data wrong size: expected: %i actuall: %i",
             SENSOR_PAYLOAD_LEN, read_result.size());
    return -1;
  }

  const uint8_t *b = read_result.data();

  out->version = b[0];
  if (out->version != 1) {
    ESP_LOGW(TAG, "UnsupportedPayloadVersion");
    return -2; // UnsupportedPayloadVersion
  }

  out->humidity_raw = b[1];
  // b[2], b[3] unused
  out->radon_sta = le16(b + 4);
  out->radon_lta = le16(b + 6);
  out->temperature_raw = le16(b + 8);
  out->pressure_raw = le16(b + 10);
  out->co2 = le16(b + 12);
  out->voc = le16(b + 14);
  // b[16], b[18] unused

  out->humidity_pct = out->humidity_raw / 2.0;
  out->temperature_c = out->temperature_raw / 100.0;
  out->pressure_hpa = out->pressure_raw / 50.0;
  out->co2 = out->co2; // already double via assignment
  out->voc = out->voc;

  // radon_or_na: valid only if 0..16383
  out->radon_sta_valid = (out->radon_sta <= 16383);
  out->radon_lta_valid = (out->radon_lta <= 16383);
  out->radon_sta_val = out->radon_sta_valid ? out->radon_sta : 0;
  out->radon_lta_val = out->radon_lta_valid ? out->radon_lta : 0;

  return 0;
}

void Application::run() {

  ESP_LOGI(TAG, "Application starting");
  platform::initialize();

  // wifi_.start();
  // wifi_.connect(CONFIG_ESP_WIFI_SSID, CONFIG_ESP_WIFI_PASSWORD);

  ble_.init();
  auto is_ready = ble_.wait_for_sync();
  if (is_ready != 0) {
    ESP_LOGW(TAG, "BLE not synced");
    return;
  }
  auto *device = ble_.find_device(
      [](const ble::Advertisement &adv) {
        if (adv.company_identifier == airthings_company_identifier) {
          return true;
        }
        return false;
      },
      pdMS_TO_TICKS(15000));

  if (!device) {
    ESP_LOGI(TAG, "Failed to find device");
    return;
  }
  ESP_LOGI(TAG, "Found device");
  ESP_ERROR_CHECK(device->connect(10'000));

  auto *service = device->discover_service(current_values_service_uuid, 10'000);
  if (!service) {
    ESP_LOGW(TAG, "Failed to find service");
    return;
  }

  auto *chr = device->discover_characteristic(service, current_values_char_uuid,
                                              10'000);
  if (!chr) {
    ESP_LOGW(TAG, "Failed to find chr");
    return;
  }

  auto chr_value = device->read_characteristic(chr, 10'000);
  if (!chr_value.has_value()) {
    ESP_LOGW(TAG, "Failed to read chr value");
    return;
  }

  sensor_reading r;
  int decode_result = decode_sensor_data(chr_value.value(), &r);
  if (decode_result != 0) {
    ESP_LOGW(TAG, "Failed to decode sensor data");
    return;
  }

  ESP_LOGI(TAG, "Co2 reading: %i", r.co2);

  ESP_ERROR_CHECK(device->disconnect(10'000));
  // wifi_.wait_until_connected();

  ESP_LOGI(TAG, "Application done");
}