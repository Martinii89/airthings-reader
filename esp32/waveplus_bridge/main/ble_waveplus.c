#include "ble_waveplus.h"
#include "app_config.h"

#include <string.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"

// ---------------------------------------------------------------------------
// NOTE ON THIS FILE
//
// NimBLE's central-role API (scan/connect/GATT discovery/read) is callback
// driven and genuinely async - this is a simplified skeleton that serializes
// it with a semaphore so ble_waveplus_read_once() can be called like a
// normal blocking function from main.c. It has NOT been build-tested against
// a real esp-idf toolchain in this environment (network access here doesn't
// reach Espressif's servers to install esp-idf). Before relying on it:
//   - Compile against your esp-idf install and fix any API drift for your
//     exact esp-idf version (NimBLE APIs have shifted slightly across
//     versions).
//   - Cross-check against esp-idf's own reference example, which is the
//     authoritative async pattern this is simplified from:
//     $IDF_PATH/examples/bluetooth/nimble/blecent
//   - Verify WAVEPLUS_SERVICE_UUID / WAVEPLUS_CURRENT_VAL_UUID and the
//     struct layout below against your working waveplus_reader (bleak)
//     implementation - that's your ground truth for both.
// ---------------------------------------------------------------------------

static const char *TAG = "ble_waveplus";

static SemaphoreHandle_t s_op_done;
static bool s_op_success;
static uint16_t s_conn_handle;
static uint16_t s_char_val_handle;
static waveplus_reading_t *s_out;
static ble_addr_t s_target_addr;
static bool s_have_target_addr = false;

// Parses the 20-byte "current values" payload published by the Wave Plus.
// Layout matches the commonly-referenced Airthings community struct - verify
// field-for-field against your existing bleak `struct.unpack` call, since
// that one is already known-good against your actual device.
static void parse_waveplus_payload(const uint8_t *data, uint16_t len, waveplus_reading_t *out)
{
    if (len < 20) {
        ESP_LOGW(TAG, "unexpected payload length %d (expected 20)", len);
    }
    out->version              = data[0];
    out->humidity_pct         = data[1] / 2.0f;
    out->radon_st_avg_bq_m3   = (uint16_t)(data[4] | (data[5] << 8));
    out->radon_lt_avg_bq_m3   = (uint16_t)(data[6] | (data[7] << 8));
    out->temperature_c        = (int16_t)(data[8] | (data[9] << 8)) / 100.0f;
    out->pressure_hpa         = (uint16_t)(data[10] | (data[11] << 8)) / 50.0f;
    out->co2_ppm              = (uint16_t)(data[12] | (data[13] << 8));
    out->voc_ppb              = (uint16_t)(data[14] | (data[15] << 8));
}

static int gatt_read_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                         struct ble_gatt_attr *attr, void *arg)
{
    if (error->status == 0 && attr->om != NULL) {
        uint16_t len = OS_MBUF_PKTLEN(attr->om);
        uint8_t buf[32] = {0};
        if (len > sizeof(buf)) len = sizeof(buf);
        ble_hs_mbuf_to_flat(attr->om, buf, len, NULL);
        parse_waveplus_payload(buf, len, s_out);
        s_op_success = true;
    } else {
        ESP_LOGE(TAG, "characteristic read failed, status=%d", error->status);
        s_op_success = false;
    }

    ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    xSemaphoreGive(s_op_done);
    return 0;
}

static int gatt_chr_disc_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                             const struct ble_gatt_chr *chr, void *arg)
{
    if (error->status == 0 && chr != NULL) {
        char uuid_str[BLE_UUID_STR_LEN];
        ble_uuid_to_str(&chr->uuid.u, uuid_str);
        if (strcasecmp(uuid_str, WAVEPLUS_CURRENT_VAL_UUID) == 0) {
            s_char_val_handle = chr->val_handle;
        }
        return 0; // keep iterating
    }

    // discovery complete (error->status == BLE_HS_EDONE on success-completion)
    if (s_char_val_handle == 0) {
        ESP_LOGE(TAG, "current-values characteristic not found");
        ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        s_op_success = false;
        xSemaphoreGive(s_op_done);
        return 0;
    }

    int rc = ble_gattc_read(conn_handle, s_char_val_handle, gatt_read_cb, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gattc_read failed rc=%d", rc);
        s_op_success = false;
        xSemaphoreGive(s_op_done);
    }
    return 0;
}

static int gatt_svc_disc_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                             const struct ble_gatt_svc *service, void *arg)
{
    if (error->status == 0 && service != NULL) {
        int rc = ble_gattc_disc_all_chrs(conn_handle, service->start_handle,
                                          service->end_handle, gatt_chr_disc_cb, NULL);
        if (rc != 0) {
            ESP_LOGE(TAG, "ble_gattc_disc_all_chrs failed rc=%d", rc);
            s_op_success = false;
            xSemaphoreGive(s_op_done);
        }
    } else if (error->status != BLE_HS_EDONE) {
        ESP_LOGE(TAG, "service discovery failed, status=%d", error->status);
        ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        s_op_success = false;
        xSemaphoreGive(s_op_done);
    }
    return 0;
}

static int gap_event_handler(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        if (s_have_target_addr &&
            memcmp(event->disc.addr.val, s_target_addr.val, 6) == 0) {
            ESP_LOGI(TAG, "found target device, connecting...");
            ble_gap_disc_cancel();

            ble_addr_t addr = event->disc.addr;
            ble_gap_connect(BLE_OWN_ADDR_PUBLIC, &addr, BLE_CONNECT_TIMEOUT_MS,
                             NULL, gap_event_handler, NULL);
        }
        return 0;
    }

    case BLE_GAP_EVENT_CONNECT: {
        if (event->connect.status == 0) {
            s_conn_handle = event->connect.conn_handle;
            ESP_LOGI(TAG, "connected, discovering service...");

            // WAVEPLUS_SERVICE_UUID = b42e1c08-ade7-11e4-89d3-123b93f75cba
            // NimBLE's ble_uuid128_t stores bytes in little-endian order,
            // i.e. reversed from how the UUID is normally written. Double
            // check this against your esp-idf version's ble_uuid.h docs -
            // this is the part most likely to need a tweak.
            static const ble_uuid128_t svc_uuid = BLE_UUID128_INIT(
                0xba, 0x5c, 0xf7, 0x93, 0x3b, 0x12, 0xd3, 0x89,
                0xe4, 0x11, 0xe7, 0xad, 0x08, 0x1c, 0x2e, 0xb4);

            int rc = ble_gattc_disc_svc_by_uuid(s_conn_handle, &svc_uuid.u,
                                                 gatt_svc_disc_cb, NULL);
            if (rc != 0) {
                ESP_LOGE(TAG, "ble_gattc_disc_svc_by_uuid failed rc=%d", rc);
                s_op_success = false;
                xSemaphoreGive(s_op_done);
            }
        } else {
            ESP_LOGE(TAG, "connect failed, status=%d", event->connect.status);
            s_op_success = false;
            xSemaphoreGive(s_op_done);
        }
        return 0;
    }

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnected");
        return 0;

    default:
        return 0;
    }
}

static void on_sync(void)
{
    ble_hs_id_infer_auto(0, NULL);

    struct ble_gap_disc_params disc_params = {
        .passive = 1,
        .filter_duplicates = 1,
    };
    ble_gap_disc(BLE_OWN_ADDR_PUBLIC, BLE_SCAN_TIMEOUT_MS, &disc_params,
                 gap_event_handler, NULL);
}

static void host_task(void *param)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

bool ble_waveplus_init(void)
{
    s_op_done = xSemaphoreCreateBinary();

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        ret = nvs_flash_init();
    }

    nimble_port_init();
    ble_hs_cfg.sync_cb = on_sync;
    // ble_svc_gap_device_name_set("waveplus-bridge");

    nimble_port_freertos_init(host_task);
    return true;
}

bool ble_waveplus_read_once(waveplus_reading_t *out)
{
    s_out = out;
    s_op_success = false;
    s_char_val_handle = 0;
    memset(out, 0, sizeof(*out));

    // Parse WAVEPLUS_MAC_ADDR ("AA:BB:CC:DD:EE:FF") into s_target_addr.
    unsigned int b[6];
    sscanf(WAVEPLUS_MAC_ADDR, "%x:%x:%x:%x:%x:%x", &b[5], &b[4], &b[3], &b[2], &b[1], &b[0]);
    for (int i = 0; i < 6; i++) s_target_addr.val[i] = (uint8_t)b[i];
    s_target_addr.type = BLE_ADDR_PUBLIC;
    s_have_target_addr = true;

    if (xSemaphoreTake(s_op_done, pdMS_TO_TICKS(BLE_SCAN_TIMEOUT_MS + BLE_CONNECT_TIMEOUT_MS + 5000)) != pdTRUE) {
        ESP_LOGE(TAG, "timed out waiting for BLE read to complete");
        return false;
    }
    return s_op_success;
}
