#pragma once
#include <stdbool.h>

// Initializes WiFi in station mode, connects, and blocks until connected
// or WIFI_CONNECT_TIMEOUT_MS elapses. Safe to call once at boot.
// Returns true on success.
bool wifi_sta_connect(void);

// Tears down the WiFi connection to save power before deep sleep.
void wifi_sta_disconnect2(void);
