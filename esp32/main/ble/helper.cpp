#include "ble/helper.hpp"
#include "esp_log.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include <cstring>
#include <string>

static constexpr char TAG[] = "BLE_ADV";

void ble::log_addr(const ble_addr_t *addr) {
  ESP_LOGI(TAG, "Address: %02X:%02X:%02X:%02X:%02X:%02X (%s)", addr->val[5],
           addr->val[4], addr->val[3], addr->val[2], addr->val[1], addr->val[0],
           addr->type == BLE_ADDR_PUBLIC ? "public" : "random");
}

static void log_uuid(const ble_uuid_t *uuid) {
  char buf[BLE_UUID_STR_LEN];

  ble_uuid_to_str(uuid, buf);

  ESP_LOGI(TAG, "Service UUID: %s", buf);
}

void ble::log_advertisement(const ble_gap_disc_desc *disc) {
  ESP_LOGI(TAG, "---- BLE Advertisement ----");

  log_addr(&disc->addr);

  ESP_LOGI(TAG, "RSSI: %d dBm", disc->rssi);

  ble_hs_adv_fields fields{};
  int rc = ble_hs_adv_parse_fields(&fields, disc->data, disc->length_data);

  if (rc != 0) {
    ESP_LOGW(TAG, "Failed parsing advertisement: %d", rc);
    return;
  }

  if (fields.name != nullptr) {
    ESP_LOGI(TAG, "Name: %.*s", fields.name_len, fields.name);
  }

  for (int i = 0; i < fields.num_uuids16; i++) {
    log_uuid(&fields.uuids16[i].u);
  }

  for (int i = 0; i < fields.num_uuids32; i++) {
    log_uuid(&fields.uuids32[i].u);
  }

  for (int i = 0; i < fields.num_uuids128; i++) {
    log_uuid(&fields.uuids128[i].u);
  }

  if (fields.mfg_data_len > 0) {
    ESP_LOGI(TAG, "Manufacturer data (%d bytes):", fields.mfg_data_len);

    ESP_LOG_BUFFER_HEX(TAG, fields.mfg_data, fields.mfg_data_len);
  }

  if (fields.svc_data_uuid16_len > 0) {
    ESP_LOGI(TAG,
             "Service data UUID16 (%d bytes):", fields.svc_data_uuid16_len);

    ESP_LOG_BUFFER_HEX(TAG, fields.svc_data_uuid16, fields.svc_data_uuid16_len);
  }

  ESP_LOGI(TAG, "---------------------------");
}