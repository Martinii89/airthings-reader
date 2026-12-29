#include "wifi_manager.hpp"
#include "esp_event_base.h"
#include "esp_log.h"
#include "esp_netif_types.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_wifi_types_generic.h"
#include "utils/str_utils.h"
#include <string_view>

// static int s_retry_num = 0;

/* The event group allows multiple bits for each event, but we only care about
 * two events:
 * - we are connected to the AP with an IP
 * - we failed to connect after the maximum amount of retries */
constexpr auto WIFI_CONNECTED_BIT = BIT0;
constexpr auto WIFI_FAIL_BIT = BIT1;

constexpr auto TAG = "wifi_manager";

/* FreeRTOS event group to signal when we are connected*/
// static EventGroupHandle_t s_wifi_event_group;

static constexpr int kMaxRetries = 5;

void wifi::WifiManager::event_handler(void *arg, esp_event_base_t event_base,
                                      int32_t event_id, void *event_data) {
  auto *self = static_cast<wifi::WifiManager *>(arg);
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (event_base == WIFI_EVENT &&
             event_id == WIFI_EVENT_STA_DISCONNECTED) {
    if (self->retry_count_ < kMaxRetries) {
      esp_wifi_connect();
      self->retry_count_++;
      ESP_LOGI(TAG, "retry to connect to the AP");
    } else {
      xEventGroupSetBits(self->connection_events_, WIFI_FAIL_BIT);
    }
    ESP_LOGI(TAG, "connect to the AP fail");
  } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
    ESP_LOGI(TAG, "got ip:" IPSTR, IP2STR(&event->ip_info.ip));
    self->retry_count_ = 0;
    xEventGroupSetBits(self->connection_events_, WIFI_CONNECTED_BIT);
  }
}

// TODO: Better split between managing wifi subsystem and wifi station

wifi::WifiManager::~WifiManager() {
  if (!started_) {
    return;
  }

  stop();
  esp_wifi_deinit();
}

void wifi::WifiManager::start() {
  if (started_) {
    return;
  }

  connection_events_ = xEventGroupCreate();
  netif_ = esp_netif_create_default_wifi_sta();

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&cfg));

  ESP_ERROR_CHECK(esp_event_handler_instance_register(
      WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, this, &wifi_handler_));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(
      IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, this, &ip_handler_));

  started_ = true;
}

void wifi::WifiManager::connect(std::string_view ssid,
                                std::string_view password) {

  // Drop any outcome latched by a previous connection attempt.
  xEventGroupClearBits(connection_events_, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);
  retry_count_ = 0;

  wifi_config_t wifi_cfg = {};
  utils::string_view_safe_copy(ssid, (char *)wifi_cfg.sta.ssid,
                               sizeof(wifi_cfg.sta.ssid));
  utils::string_view_safe_copy(password, (char *)wifi_cfg.sta.password,
                               sizeof(wifi_cfg.sta.password));

  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
  ESP_ERROR_CHECK(esp_wifi_start());
  // Avoid missing short-lived UDP responses while WiFi is active. Deep sleep
  // still provides the main power saving between measurement cycles.
  ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

  ESP_LOGI(TAG, "wifi_init_sta finished (power save disabled).");
}
bool wifi::WifiManager::wait_until_connected(int timeout_ms) {
  /* Waiting until either the connection is established (WIFI_CONNECTED_BIT) or
   * connection failed for the maximum number of re-tries (WIFI_FAIL_BIT). The
   * bits are set by event_handler() (see above) */
  EventBits_t bits =
      xEventGroupWaitBits(connection_events_,
                          WIFI_CONNECTED_BIT | WIFI_FAIL_BIT, pdFALSE, pdFALSE,
                          pdMS_TO_TICKS(timeout_ms));

  wifi_config_t wifi_cfg = {};
  esp_wifi_get_config(WIFI_IF_STA, &wifi_cfg);
  /* xEventGroupWaitBits() returns the bits before the call returned, hence we
   * can test which event actually happened. */
  if (bits & WIFI_CONNECTED_BIT) {
    ESP_LOGI(TAG, "connected to ap SSID:%s", wifi_cfg.sta.ssid);
    return true;
  }
  if (bits & WIFI_FAIL_BIT) {
    ESP_LOGW(TAG, "Failed to connect to SSID:%s", wifi_cfg.sta.ssid);
  } else {
    ESP_LOGW(TAG, "Timed out connecting to SSID:%s", wifi_cfg.sta.ssid);
  }
  return false;
}
void wifi::WifiManager::stop() {
  if (wifi_handler_) {
    esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                          wifi_handler_);
    wifi_handler_ = nullptr;
  }

  if (ip_handler_) {
    esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                          ip_handler_);
    ip_handler_ = nullptr;
  }

  if (netif_) {
    esp_netif_destroy_default_wifi(netif_);
    netif_ = nullptr;
  }

  esp_wifi_scan_stop();
  esp_wifi_disconnect();
  esp_wifi_stop();

  if (connection_events_) {
    vEventGroupDelete(connection_events_);
    connection_events_ = nullptr;
  }
}
