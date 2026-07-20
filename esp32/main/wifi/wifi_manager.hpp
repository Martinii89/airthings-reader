#pragma once

#include "esp_event_base.h"
#include "esp_netif_types.h"
#include "freertos/idf_additions.h"
#include <string_view>

namespace wifi {

class WifiManager {
public:
  WifiManager() = default;
  ~WifiManager();

  // 1. Disable Copy Operations
  WifiManager(const WifiManager &) = delete;            // Copy Constructor
  WifiManager &operator=(const WifiManager &) = delete; // Copy Assignment

  // 2. Disable Move Operations
  WifiManager(WifiManager &&) = delete;            // Move Constructor
  WifiManager &operator=(WifiManager &&) = delete; // Move Assignment

  void start();
  void stop();

  void connect(std::string_view ssid, std::string_view password);
  void wait_until_connected();

private:
  EventGroupHandle_t connection_events_;
  esp_netif_t *netif_;
  esp_event_handler_instance_t wifi_handler_;
  esp_event_handler_instance_t ip_handler_;

  int retry_count_ = 0;
  bool started_ = false;

  static void event_handler(void *arg, esp_event_base_t event_base,
                            int32_t event_id, void *event_data);
};
} // namespace wifi