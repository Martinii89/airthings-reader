#pragma once

#include <cstddef>

namespace platform {

// True when the system clock looks sane (>= 2026-01-01 UTC). System time is
// kept across deep sleep via the RTC, but the internal RC oscillator drifts
// over time. ensure_time_synced() re-syncs via SNTP when the configured
// interval (CONFIG_WAVEPLUS_SNTP_RESYNC_HOURS) has elapsed.
bool time_is_valid();

// Ensures the clock is set, syncing via SNTP (CONFIG_WAVEPLUS_SNTP_SERVER)
// if needed. Requires WiFi to be connected. Returns true when time is
// usable; false when a required sync failed.
bool ensure_time_synced(int timeout_ms = 10'000);

// Writes the current UTC time as "YYYY-MM-DDTHH:MM:SSZ" into `buf`
// (including NUL). This is the format the dashboard's
// z.string().datetime() schema accepts. Returns false when the clock is
// not valid or the buffer is too small (< 21 bytes).
bool format_utc_now(char *buf, size_t buf_len);

} // namespace platform
