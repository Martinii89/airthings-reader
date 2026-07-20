#pragma once
#include <stdbool.h>
#include "ble_waveplus.h"

// POSTs `reading` as JSON to API_ENDPOINT_URL. Returns true on 2xx response.
bool http_post_reading(const waveplus_reading_t *reading);
