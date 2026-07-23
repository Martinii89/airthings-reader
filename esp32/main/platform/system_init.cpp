#include "esp_netif.h"
#include "event_loop.hpp"
#include "nvs.hpp"

namespace platform {

void initialize() {

  // init nvs
  NVS::init();

  // init netif
  ESP_ERROR_CHECK(esp_netif_init());

  // init main event loop
  EventLoop::init();
}
} // namespace platform
