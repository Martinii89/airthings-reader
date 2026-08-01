#pragma once

#include <cstddef>

namespace platform {

// True when the system clock looks sane (>= 2026-01-01 UTC). System time is
// kept across deep sleep via the RTC.
bool time_is_valid();

// Syncs the clock via SNTP (CONFIG_WAVEPLUS_SNTP_SERVER) on every call.
// Requires WiFi to be connected. Returns true when time is usable (either
// the sync succeeded or the previously-set RTC time is still valid),
// false only when a required first-boot sync failed.
bool ensure_time_synced(int timeout_ms = 10'000);

// Writes the current UTC time as "YYYY-MM-DDTHH:MM:SSZ" into `buf`
// (including NUL). This is the format the dashboard's
// z.string().datetime() schema accepts. Returns false when the clock is
// not valid or the buffer is too small (< 21 bytes).
bool format_utc_now(char *buf, size_t buf_len);

} // namespace platform
