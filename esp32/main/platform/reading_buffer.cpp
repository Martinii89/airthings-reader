#include "reading_buffer.hpp"

#include "esp_log.h"
#include "nvs_flash.h"

#include <cstdio>
#include <cstring>

namespace {

constexpr auto TAG = "ReadingBuffer";

} // namespace

esp_err_t platform::ReadingBuffer::init() {
  esp_err_t err = nvs_open(kNamespace, NVS_READWRITE, &handle_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
    return err;
  }

  uint32_t meta = 0;
  err = nvs_get_u32(handle_, kMetaKey, &meta);
  if (err == ESP_OK) {
    write_idx_ = (uint16_t)(meta >> 16);
    count_ = (uint16_t)(meta & 0xFFFF);
    if (write_idx_ >= kCapacity || count_ > kCapacity) {
      ESP_LOGW(TAG, "corrupt meta (write=%u count=%u), resetting", write_idx_,
               count_);
      write_idx_ = 0;
      count_ = 0;
      save_meta();
    }
  } else if (err == ESP_ERR_NVS_NOT_FOUND) {
    write_idx_ = 0;
    count_ = 0;
  } else {
    ESP_LOGW(TAG, "failed to read meta: %s", esp_err_to_name(err));
  }

  ESP_LOGI(TAG, "buffer ready: %u buffered reading(s)", count_);
  return ESP_OK;
}

void platform::ReadingBuffer::slot_key(uint16_t idx, char *out,
                                       size_t out_len) {
  snprintf(out, out_len, "r%03u", idx);
}

uint16_t platform::ReadingBuffer::oldest_idx() const {
  return (uint16_t)((write_idx_ + kCapacity - count_) % kCapacity);
}

esp_err_t platform::ReadingBuffer::save_meta() {
  uint32_t meta = ((uint32_t)write_idx_ << 16) | count_;
  return nvs_set_u32(handle_, kMetaKey, meta);
}

bool platform::ReadingBuffer::store(const char *json) {
  char key[8];
  slot_key(write_idx_, key, sizeof(key));

  size_t len = strlen(json) + 1;
  if (len > kMaxJsonLen) {
    ESP_LOGE(TAG, "reading too large: %u > %u", (unsigned)len,
             (unsigned)kMaxJsonLen);
    return false;
  }

  esp_err_t err = nvs_set_blob(handle_, key, json, len);
  if (err == ESP_OK) {
    write_idx_ = (uint16_t)((write_idx_ + 1) % kCapacity);
    if (count_ < kCapacity) {
      count_++;
    } else {
      ESP_LOGW(TAG, "buffer full, dropping oldest reading");
    }
    err = save_meta();
  }
  if (err == ESP_OK) {
    err = nvs_commit(handle_);
  }

  if (err != ESP_OK) {
    ESP_LOGE(TAG, "store failed: %s", esp_err_to_name(err));
    return false;
  }
  ESP_LOGI(TAG, "buffered reading (%u total)", count_);
  return true;
}

bool platform::ReadingBuffer::peek_oldest(char *buf, size_t buf_len) {
  if (count_ == 0) {
    return false;
  }

  char key[8];
  slot_key(oldest_idx(), key, sizeof(key));

  size_t len = buf_len;
  esp_err_t err = nvs_get_blob(handle_, key, buf, &len);
  if (err != ESP_OK) {
    // A short buffer reports ESP_ERR_NVS_INVALID_LENGTH; missing slot means
    // meta and blobs disagree -- treat both as "nothing usable here" and
    // drop the entry so the ring can make progress.
    ESP_LOGW(TAG, "peek failed for %s: %s", key, esp_err_to_name(err));
    return false;
  }
  buf[buf_len - 1] = '\0'; // defensive; blobs are stored NUL-terminated
  return true;
}

void platform::ReadingBuffer::drop_oldest() {
  if (count_ == 0) {
    return;
  }
  count_--;
  if (save_meta() == ESP_OK) {
    nvs_commit(handle_);
  }
}
