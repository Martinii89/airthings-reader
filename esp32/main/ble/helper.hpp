#pragma once

#include "nimble/ble.h"
struct ble_gap_disc_desc;
// struct ble_addr_t;

namespace ble {

void log_addr(const ble_addr_t *addr);
void log_advertisement(const ble_gap_disc_desc *disc);
} // namespace ble
