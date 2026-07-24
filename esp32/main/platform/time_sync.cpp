#include "time_sync.hpp"

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "sdkconfig.h"

#include <ctime>

namespace {

constexpr auto TAG = "time_sync";

// 2026-01-01T00:00:00Z -- any time below this means the clock was never set.
constexpr time_t kMinValidTime = 1767225600;

// Epoch of the last successful SNTP sync. Survives deep sleep (RTC memory).
RTC_DATA_ATTR time_t s_last_sync_epoch = 0;

} // namespace

bool platform::time_is_valid() { return time(nullptr) >= kMinValidTime; }

bool platform::ensure_time_synced(int timeout_ms) {
  time_t now = time(nullptr);

  if (now >= kMinValidTime && CONFIG_WAVEPLUS_SNTP_RESYNC_HOURS > 0 &&
      s_last_sync_epoch > 0 &&
      (now - s_last_sync_epoch) <
          (time_t)CONFIG_WAVEPLUS_SNTP_RESYNC_HOURS * 3600) {
    // Clock is valid and not yet due for a resync.
    return true;
  }

  esp_sntp_config_t config =
      ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_WAVEPLUS_SNTP_SERVER);
  esp_err_t err = esp_netif_sntp_init(&config);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "esp_netif_sntp_init failed: %s", esp_err_to_name(err));
    return false;
  }

  err = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(timeout_ms));
  esp_netif_sntp_deinit();

  if (err != ESP_OK || !time_is_valid()) {
    ESP_LOGW(TAG, "SNTP sync failed: %s", esp_err_to_name(err));
    return false;
  }

  s_last_sync_epoch = time(nullptr);

  char buf[32];
  format_utc_now(buf, sizeof(buf));
  ESP_LOGI(TAG, "time synced: %s", buf);
  return true;
}

bool platform::format_utc_now(char *buf, size_t buf_len) {
  if (!time_is_valid()) {
    return false;
  }
  time_t now = time(nullptr);
  struct tm utc;
  gmtime_r(&now, &utc);
  size_t written = strftime(buf, buf_len, "%Y-%m-%dT%H:%M:%SZ", &utc);
  return written > 0;
}
