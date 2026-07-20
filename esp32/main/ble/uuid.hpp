#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "host/ble_uuid.h"

namespace ble {

class Uuid128 {
public:
  consteval explicit Uuid128(std::string_view str) : uuid_{} {
    if (str.size() != 36 || str[8] != '-' || str[13] != '-' || str[18] != '-' ||
        str[23] != '-') {
      throw "Invalid UUID-128 format";
    }

    const char *str_ptr = str.end() - 2;
    uint8_t *u8p = uuid_.value;
    int bytes_parsed = 0;

    for (int i = 0; i < 16; i++) {
      *u8p = hex_digit(*str_ptr) << 4 | hex_digit(*(str_ptr + 1));
      bytes_parsed++;
      if (str_ptr == str.begin()) {
        break;
      }
      if (*(str_ptr - 1) == '-') {
        str_ptr--;
      }
      if (str_ptr - str.begin() < 2) {
        break;
      }
      str_ptr -= 2;
      u8p++;
    }

    if (bytes_parsed != 16) {
      throw "Parser error: bytes_parsed != 16";
    }

    uuid_.u.type = BLE_UUID_TYPE_128;
  }

  bool operator==(const ble_uuid_t &other) const {
    return ble_uuid_cmp(get(), &other) == 0;
  }

  bool operator==(const ble_uuid_any_t &other) const {
    return ble_uuid_cmp(get(), &other.u) == 0;
  }

  [[nodiscard]]
  constexpr const ble_uuid_t *get() const noexcept {
    return &uuid_.u;
  }

private:
  ble_uuid128_t uuid_{};

  static consteval uint8_t hex_digit(char c) {
    if (c >= '0' && c <= '9') {
      return static_cast<uint8_t>(c - '0');
    }

    if (c >= 'a' && c <= 'f') {
      return static_cast<uint8_t>(c - 'a' + 10);
    }

    if (c >= 'A' && c <= 'F') {
      return static_cast<uint8_t>(c - 'A' + 10);
    }

    throw "Invalid hexadecimal digit";
  }
};

} // namespace ble