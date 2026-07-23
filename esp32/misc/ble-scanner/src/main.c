#include "ble_gatt_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>

// GATT characteristic UUID that exposes the current sensor values
#define CURRENT_VALUES_UUID "b42e2a68-ade7-11e4-89d3-123b93f75cba"

#define SENSOR_PAYLOAD_LEN 20

typedef struct {
    uint8_t version;
    uint8_t humidity_raw;
    uint16_t radon_sta;
    uint16_t radon_lta;
    uint16_t temperature_raw;
    uint16_t pressure_raw;
    uint16_t co2;
    uint16_t voc;
    // decoded/derived fields
    double humidity_pct;
    double temperature_c;
    double pressure_hpa;
    bool radon_sta_valid;
    bool radon_lta_valid;
    int radon_sta_val;
    int radon_lta_val;
} sensor_reading;

// Little-endian read helpers (portable, no alignment assumptions)
static uint16_t le16(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

static int decode_sensor_data(const characteristic_read_result_t *read_result,
                              sensor_reading *out) {
    if (read_result->length < SENSOR_PAYLOAD_LEN)
        return -1;

    const uint8_t *b = read_result->data;

    out->version = b[0];
    if (out->version != 1)
        return -2; // UnsupportedPayloadVersion

    out->humidity_raw = b[1];
    // b[2], b[3] unused
    out->radon_sta = le16(b + 4);
    out->radon_lta = le16(b + 6);
    out->temperature_raw = le16(b + 8);
    out->pressure_raw = le16(b + 10);
    out->co2 = le16(b + 12);
    out->voc = le16(b + 14);
    // b[16], b[18] unused

    out->humidity_pct = out->humidity_raw / 2.0;
    out->temperature_c = out->temperature_raw / 100.0;
    out->pressure_hpa = out->pressure_raw / 50.0;
    out->co2 = out->co2; // already double via assignment
    out->voc = out->voc;

    // radon_or_na: valid only if 0..16383
    out->radon_sta_valid = (out->radon_sta <= 16383);
    out->radon_lta_valid = (out->radon_lta <= 16383);
    out->radon_sta_val = out->radon_sta_valid ? out->radon_sta : 0;
    out->radon_lta_val = out->radon_lta_valid ? out->radon_lta : 0;

    return 0;
}

int main(int argc, char **argv) {
    ble_client_t *client = NULL;
    ble_result_t result = ble_client_create(&client);
    if (result != BLE_OK) {
        fprintf(stderr, "Failed to create BLE client: %d\n", result);
        return 1;
    }

    result = ble_start_scan(client);
    if (result != BLE_OK) {
        fprintf(stderr, "Failed to start scan: %d\n", result);
        ble_client_destroy(client);
        return 1;
    }

    fprintf(stdout, "Scanning for BLE devices...\n");

    // // Wait for a device with a specific address (replace with actual address)
    const char *target_address = "F4:60:77:75:7D:E2"; // Replace with the actual device address
    ble_device_t *device = NULL;
    result = ble_find_device(client, target_address, 15000, &device); // Wait up to 15 seconds
    if (result != BLE_OK) {
        fprintf(stderr, "Device not found: %d\n", result);
        ble_stop_scan(client);
        ble_client_destroy(client);
        return 1;
    }

    result = ble_stop_scan(client);
    if (result != BLE_OK) {
        fprintf(stderr, "Failed to stop scan: %d\n", result);
        ble_client_destroy(client);
        return 1;
    }

    fprintf(stdout, "Found device: %s\n", target_address);

    ble_device_connect(device); // Connect to the device (optional, depending on your use case)

    fprintf(stdout, "Reading characteristic %s from device %s...\n", CURRENT_VALUES_UUID,
            target_address);

    characteristic_read_result_t *read_result = ble_device_characteristic_read(
        device, CURRENT_VALUES_UUID); // Read a characteristic (replace with actual UUIDs)
    if (read_result) {
        sensor_reading r;
        int decode_result = decode_sensor_data(read_result, &r);
        if (decode_result == 0) {
            fprintf(stdout, "Current Co2: %i\n", r.co2);
        }
    }

    fprintf(stdout, "Finished reading characteristic.\n");
    // Disconnect from the device (optional, depending on your use case)
    ble_device_disconnect(device);

    fprintf(stdout, "Disconnected from device: %s\n", target_address);

    ble_device_destroy(device); // Clean up the device object after use

    // // Connect to the device
    // result = ble_device_connect(device);
    // if (result != BLE_OK) {
    //     fprintf(stderr, "Failed to connect to device: %d\n", result);
    //     ble_stop_scan(client);
    //     ble_client_destroy(client);
    //     return 1;
    // }

    // // Perform operations with the connected device...

    // // Disconnect from the device
    // result = ble_device_disconnect(device);
    // if (result != BLE_OK) {
    //     fprintf(stderr, "Failed to disconnect from device: %d\n", result);
    // }

    // // Clean up
    fprintf(stdout, "Scan stopped.\n");
    ble_client_destroy(client);

    fprintf(stdout, "BLE client operations completed successfully.\n");

    return 0;
}