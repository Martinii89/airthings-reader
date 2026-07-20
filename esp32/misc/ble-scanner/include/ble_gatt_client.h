#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_DEFAULT_ADAPTER_NAME "hci0"

/*----------------------------------------------------------------------
 * Opaque types
 *--------------------------------------------------------------------*/

typedef struct ble_client ble_client_t;
typedef struct ble_adapter ble_adapter_t;
typedef struct ble_device ble_device_t;
typedef struct ble_service ble_service_t;
typedef struct ble_characteristic ble_characteristic_t;

/*----------------------------------------------------------------------
 * Result codes
 *--------------------------------------------------------------------*/

typedef enum {
    BLE_OK = 0,

    BLE_ERROR,
    BLE_ERROR_TIMEOUT,
    BLE_ERROR_NOT_FOUND,
    BLE_ERROR_DISCONNECTED,
    BLE_ERROR_INVALID_ARGUMENT,
    BLE_ERROR_NOT_SUPPORTED,
    BLE_ERROR_IO,
    BLE_ERROR_NOT_POWERED,
} ble_result_t;

/*----------------------------------------------------------------------
 * Library lifetime
 *--------------------------------------------------------------------*/

ble_result_t ble_client_create(ble_client_t **client);

void ble_client_destroy(ble_client_t *client);

/*----------------------------------------------------------------------
 * Discovery
 *--------------------------------------------------------------------*/

ble_result_t ble_start_scan(ble_client_t *client);

ble_result_t ble_stop_scan(ble_client_t *client);

/*
 * Wait for a device to appear.
 *
 * timeout_ms:
 *     0     = don't wait
 *    >0     = wait up to timeout
 *    -1     = wait forever
 */
ble_result_t ble_find_device(ble_client_t *client, const char *address, int timeout_ms,
                             ble_device_t **device);

/*----------------------------------------------------------------------
 * Device
 *--------------------------------------------------------------------*/

typedef struct characteristic_read_result {
    uint8_t *data;
    size_t length;
} characteristic_read_result_t;

ble_result_t ble_device_connect(ble_device_t *device);

ble_result_t ble_device_disconnect(ble_device_t *device);

int ble_device_is_connected(ble_device_t *device);

characteristic_read_result_t *ble_device_characteristic_read(ble_device_t *device,
                                                             const char *characteristic_uuid);
void ble_device_destroy(ble_device_t *device);

/*----------------------------------------------------------------------
 * GATT Services
 *--------------------------------------------------------------------*/

ble_result_t ble_device_get_service(ble_device_t *device, const char *uuid,
                                    ble_service_t **service);

/*----------------------------------------------------------------------
 * GATT Characteristics
 *--------------------------------------------------------------------*/

ble_result_t ble_service_get_characteristic(ble_service_t *service, const char *uuid,
                                            ble_characteristic_t **characteristic);

/*----------------------------------------------------------------------
 * Read / Write
 *--------------------------------------------------------------------*/

ble_result_t ble_characteristic_read(ble_characteristic_t *characteristic, void *buffer,
                                     size_t buffer_size, size_t *bytes_read);

ble_result_t ble_characteristic_write(ble_characteristic_t *characteristic, const void *buffer,
                                      size_t length);

/*----------------------------------------------------------------------
 * Notifications
 *--------------------------------------------------------------------*/

typedef void (*ble_notification_callback_t)(ble_characteristic_t *characteristic,
                                            const uint8_t *data, size_t length, void *user_data);

ble_result_t ble_characteristic_subscribe(ble_characteristic_t *characteristic,
                                          ble_notification_callback_t callback, void *user_data);

ble_result_t ble_characteristic_unsubscribe(ble_characteristic_t *characteristic);

/*----------------------------------------------------------------------
 * Information
 *--------------------------------------------------------------------*/

const char *ble_device_get_address(ble_device_t *device);

const char *ble_device_get_name(ble_device_t *device);

const char *ble_service_get_uuid(ble_service_t *service);

const char *ble_characteristic_get_uuid(ble_characteristic_t *characteristic);

#ifdef __cplusplus
}
#endif
