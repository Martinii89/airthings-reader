#pragma once

#include "esp_err.h"
#include "nvs.h"

#include <cstddef>

namespace platform {

// Write-behind buffer for readings that could not be POSTed, mirroring the
// Python client's readings.jsonl: a failed upload is stored locally and
// drained on a later cycle. Re-POSTing is safe because the API endpoint is
// idempotent (ON CONFLICT (ts) DO NOTHING).
//
// Implemented as a fixed-size ring in NVS flash (no data partition needed;
// the NVS partition is 24 KB and a slot is ~300 bytes). When full, storing
// overwrites the oldest entry (drop-oldest). 40 slots at a 10-minute poll
// interval covers ~6.5 hours of outage.
class ReadingBuffer {
public:
  static constexpr size_t kMaxJsonLen = 288; // including NUL
  static constexpr uint16_t kCapacity = 40;

  // Opens the NVS namespace and loads the ring metadata. Safe to call on
  // every boot; a fresh namespace starts empty.
  esp_err_t init();

  // Appends a JSON reading (NUL-termination is stored as part of the blob).
  // Returns false on NVS write failure.
  bool store(const char *json);

  uint16_t count() const { return count_; }

  // Copies the oldest entry into `buf` (always NUL-terminated on success).
  // Returns false when the buffer is empty or `buf_len` is too small.
  bool peek_oldest(char *buf, size_t buf_len);

  // Advances past the oldest entry. The slot's blob is left in flash and
  // overwritten by a future store() -- cheaper than erasing, and bounded
  // reads make the stale bytes unreachable.
  void drop_oldest();

private:
  static constexpr const char *kNamespace = "rdbuf";
  static constexpr const char *kMetaKey = "meta";

  nvs_handle_t handle_{};
  uint16_t write_idx_ = 0;
  uint16_t count_ = 0;

  uint16_t oldest_idx() const;
  esp_err_t save_meta();
  static void slot_key(uint16_t idx, char *out, size_t out_len);
};

} // namespace platform
