#include "event_loop.hpp"
#include "esp_event.h"

void platform::EventLoop::init() {

  ESP_ERROR_CHECK(esp_event_loop_create_default());
}