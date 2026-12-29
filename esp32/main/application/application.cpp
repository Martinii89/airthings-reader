#include "application.hpp"

#include "ble/uuid.hpp"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "platform/system_init.hpp"
#include "platform/time_sync.hpp"
#include "sdkconfig.h"

#include <cstring>

namespace {

constexpr auto TAG = "Application";

constexpr uint16_t airthings_company_identifier = 0x0334;

// GATT service/characteristic exposing the current sensor values
const auto current_values_service_uuid =
    ble::Uuid128("b42e1c08-ade7-11e4-89d3-123b93f75cba");
const auto current_values_char_uuid =
    ble::Uuid128("b42e2a68-ade7-11e4-89d3-123b93f75cba");

constexpr int BLE_SCAN_TIMEOUT_MS = 15'000;
constexpr int BLE_OP_TIMEOUT_MS = 10'000;
constexpr int WIFI_CONNECT_TIMEOUT_MS = 20'000;
// lwIP waits 15 seconds for each response; allow a retry before giving up.
constexpr int SNTP_SYNC_TIMEOUT_MS = 35'000;

// Survives deep sleep (RTC memory). Observability only -- the deep-sleep
// cycle itself is the retry mechanism, so there is no restart escalation.
RTC_DATA_ATTR uint32_t s_consecutive_failures = 0;

void record_failure(const char *phase) {
  s_consecutive_failures++;
  ESP_LOGW(TAG, "%s failed (%lu consecutive cycle failure(s))", phase,
           (unsigned long)s_consecutive_failures);
}

// Joins the configured base URL with the readings endpoint, mirroring
// waveplus_common/api.py: WAVEPLUS_API_URL is a base URL (no trailing
// slash) and the client appends the path.
bool build_api_url(char *out, size_t out_len) {
  const char *base = CONFIG_WAVEPLUS_API_URL;
  size_t base_len = strlen(base);
  while (base_len > 0 && base[base_len - 1] == '/') {
    base_len--;
  }
  int n = snprintf(out, out_len, "%.*s/api/readings", (int)base_len, base);
  return n > 0 && (size_t)n < out_len;
}

// Parses "AA:BB:CC:DD:EE:FF" into 6 bytes (canonical print order).
bool parse_mac(const char *str, uint8_t out[6]) {
  if (strlen(str) != 17) {
    return false;
  }
  auto hex = [](char c) -> int {
    if (c >= '0' && c <= '9') {
      return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
      return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
      return c - 'A' + 10;
    }
    return -1;
  };
  for (int i = 0; i < 6; i++) {
    int hi = hex(str[i * 3]);
    int lo = hex(str[i * 3 + 1]);
    if (hi < 0 || lo < 0 || (i < 5 && str[i * 3 + 2] != ':')) {
      return false;
    }
    out[i] = (uint8_t)(hi << 4 | lo);
  }
  return true;
}

} // namespace

bool Application::read_sensor(sensor::Reading &out) {
  ble_.init();
  if (ble_.wait_for_sync() != 0) {
    ESP_LOGW(TAG, "BLE host did not sync");
    return false;
  }

  uint8_t target_mac[6] = {};
  const bool has_target_mac = parse_mac(CONFIG_WAVEPLUS_DEVICE_MAC, target_mac);

  auto *device = ble_.find_device(
      [&](const ble::Advertisement &adv) {
        if (adv.company_identifier != airthings_company_identifier) {
          return false;
        }
        // NimBLE stores the address air-order (LSB first); print it in the
        // canonical form so it can be pinned via CONFIG_WAVEPLUS_DEVICE_MAC.
        ESP_LOGI(TAG, "Airthings device seen: %02X:%02X:%02X:%02X:%02X:%02X",
                 adv.address[5], adv.address[4], adv.address[3],
                 adv.address[2], adv.address[1], adv.address[0]);
        if (!has_target_mac) {
          return true;
        }
        for (int i = 0; i < 6; i++) {
          if (adv.address[i] != target_mac[5 - i]) {
            return false;
          }
        }
        return true;
      },
      pdMS_TO_TICKS(BLE_SCAN_TIMEOUT_MS));

  if (!device) {
    ESP_LOGW(TAG, "no matching device found");
    return false;
  }
  if (device->connect(BLE_OP_TIMEOUT_MS) != ESP_OK) {
    ESP_LOGW(TAG, "connect failed");
    return false;
  }

  // From here on we hold a connection: every failure path must disconnect
  // (best effort) before returning.
  bool ok = false;
  auto *service =
      device->discover_service(current_values_service_uuid, BLE_OP_TIMEOUT_MS);
  if (!service) {
    ESP_LOGW(TAG, "current-values service not found");
  } else {
    auto *chr = device->discover_characteristic(
        service, current_values_char_uuid, BLE_OP_TIMEOUT_MS);
    if (!chr) {
      ESP_LOGW(TAG, "current-values characteristic not found");
    } else {
      auto value = device->read_characteristic(chr, BLE_OP_TIMEOUT_MS);
      if (!value.has_value()) {
        ESP_LOGW(TAG, "characteristic read failed");
      } else if (sensor::decode_sensor_data(value.value(), &out) != 0) {
        ESP_LOGW(TAG, "payload decode failed");
      } else {
        ok = true;
      }
    }
  }

  esp_err_t err = device->disconnect(BLE_OP_TIMEOUT_MS);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "disconnect failed: %s", esp_err_to_name(err));
  }

  if (ok) {
    char radon_sta[8];
    char radon_lta[8];
    if (out.radon_sta_valid) {
      snprintf(radon_sta, sizeof(radon_sta), "%u", out.radon_sta);
    } else {
      snprintf(radon_sta, sizeof(radon_sta), "n/a");
    }
    if (out.radon_lta_valid) {
      snprintf(radon_lta, sizeof(radon_lta), "%u", out.radon_lta);
    } else {
      snprintf(radon_lta, sizeof(radon_lta), "n/a");
    }
    ESP_LOGI(TAG,
             "reading: temp=%.2fC hum=%.1f%% pressure=%.2fhPa co2=%uppm "
             "voc=%uppb radon(st/lt)=%s/%s Bq/m3",
             out.temperature_c, out.humidity_pct, out.pressure_hpa,
             out.co2_ppm, out.voc_ppb, radon_sta, radon_lta);
  }
  return ok;
}

void Application::drain_buffer(const char *api_url) {
  char buf[platform::ReadingBuffer::kMaxJsonLen];
  while (buffer_.count() > 0) {
    if (!buffer_.peek_oldest(buf, sizeof(buf))) {
      // Unreadable/corrupt entry: skip it so the ring can make progress.
      buffer_.drop_oldest();
      continue;
    }
    // One attempt each: connectivity is already proven by the current
    // cycle's successful POST, and the original POST already spent its
    // retry budget before the reading was buffered.
    ESP_LOGI(TAG, "draining buffered reading: %s", buf);
    if (!http_.post_json(api_url, CONFIG_WAVEPLUS_API_KEY, buf, 10'000, 1,
                         0)) {
      ESP_LOGW(TAG, "drain stopped, %u reading(s) remain", buffer_.count());
      return;
    }
    buffer_.drop_oldest();
    ESP_LOGI(TAG, "drained buffered reading, %u remain", buffer_.count());
  }
}

void Application::sleep_until_next_cycle() {
  ESP_LOGI(TAG, "sleeping for %d minute(s)",
           CONFIG_WAVEPLUS_POLL_INTERVAL_MINUTES);
  esp_deep_sleep((uint64_t)CONFIG_WAVEPLUS_POLL_INTERVAL_MINUTES * 60ULL *
                 1'000'000ULL);
}

void Application::run() {
  ESP_LOGI(TAG, "Application starting");
  platform::initialize();

  if (buffer_.init() != ESP_OK) {
    // Non-fatal: the cycle still reads and uploads, just without
    // write-behind on failure.
    ESP_LOGW(TAG, "reading buffer unavailable");
  }

  sensor::Reading reading{};
  const bool sensor_ok = read_sensor(reading);
  esp_err_t ble_err = ble_.deinit();
  if (ble_err != ESP_OK) {
    ESP_LOGW(TAG, "BLE teardown failed: %s", esp_err_to_name(ble_err));
  }
  if (!sensor_ok) {
    record_failure("BLE read");
    sleep_until_next_cycle();
    return; // unreachable unless deep sleep setup failed
  }

  // Timestamp as close to the read as possible: after the first SNTP sync
  // the clock survives deep sleep and is re-synced on every cycle, so this
  // is normally exact. On the first boot the clock is not set yet and the
  // timestamp is taken after the SNTP sync below instead.
  char timestamp[24] = {};
  bool have_timestamp = platform::format_utc_now(timestamp, sizeof(timestamp));

  char json[platform::ReadingBuffer::kMaxJsonLen];
  bool have_json = false;
  bool posted = false;
  char api_url[192];

  auto serialize_reading = [&]() {
    have_json =
        have_timestamp &&
        sensor::reading_to_json(json, sizeof(json), reading, timestamp) > 0;
    if (have_timestamp && !have_json) {
      ESP_LOGE(TAG, "failed to serialize reading");
    }
  };

  // Preserve a reading with a valid RTC timestamp even if WiFi never connects.
  // A later successful SNTP sync refreshes both the timestamp and JSON below.
  serialize_reading();

  wifi_.start();
  wifi_.connect(CONFIG_ESP_WIFI_SSID, CONFIG_ESP_WIFI_PASSWORD);
  if (!wifi_.wait_until_connected(WIFI_CONNECT_TIMEOUT_MS)) {
    ESP_LOGW(TAG, "WiFi connect failed");
  } else if (CONFIG_WAVEPLUS_API_URL[0] == '\0') {
    ESP_LOGE(TAG, "CONFIG_WAVEPLUS_API_URL is empty -- set it via "
                  "idf.py menuconfig (Wave Plus Bridge Configuration)");
  } else if (!build_api_url(api_url, sizeof(api_url))) {
    ESP_LOGE(TAG, "CONFIG_WAVEPLUS_API_URL too long");
  } else {
    if (platform::ensure_time_synced(SNTP_SYNC_TIMEOUT_MS)) {
      have_timestamp = platform::format_utc_now(timestamp, sizeof(timestamp));
      serialize_reading();
    }
    if (have_json) {
      ESP_LOGI(TAG, "POST %s", json);
      posted = http_.post_json(api_url, CONFIG_WAVEPLUS_API_KEY, json);
      if (posted) {
        drain_buffer(api_url);
      }
    } else if (!have_timestamp) {
      ESP_LOGW(TAG, "no valid clock; cannot timestamp the reading");
    }
  }

  if (posted) {
    s_consecutive_failures = 0;
    ESP_LOGI(TAG, "cycle complete");
  } else {
    if (have_json) {
      buffer_.store(json);
    } else if (!have_timestamp) {
      ESP_LOGW(TAG, "dropping reading (no timestamp to buffer it with)");
    }
    record_failure("upload");
  }

  wifi_.stop();
  sleep_until_next_cycle();
}
