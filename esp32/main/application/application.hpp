#pragma once

#include "ble/ble_manager.hpp"
#include "network/http_client.hpp"
#include "wifi/wifi_manager.hpp"

class Application {
public:
  void run();

private:
  wifi::WifiManager wifi_;
  ble::BleManager &ble_ = ble::BleManager::instance();
  network::HttpClient http_;
};