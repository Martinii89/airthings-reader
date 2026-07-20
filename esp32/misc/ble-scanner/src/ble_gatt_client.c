#include "ble_gatt_client.h"
#include <gio/gio.h>
#include <stdlib.h>

#include "bluez-generated.h"

#define BLUEZ_BUS_NAME "org.bluez"
#define BLUEZ_OBJECT_PATH "/"

/* ---- helpers -------------------------------------------------------- */

typedef gboolean (*BluezDeviceBoolGetter)(BluezDevice1 *);

typedef struct {
    GMainLoop *loop;
    BluezDeviceBoolGetter getter;
    gboolean done;
} BoolPropertyWait;

static void on_bool_property_notify(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    BoolPropertyWait *w = user_data;
    (void)pspec;

    if (w->getter(BLUEZ_DEVICE1(obj))) {
        w->done = TRUE;
        g_main_loop_quit(w->loop);
    }
}

static gboolean on_bool_property_timeout(gpointer user_data) {
    BoolPropertyWait *w = user_data;
    g_main_loop_quit(w->loop);
    g_print("on_bool_property_timeout\n");
    return G_SOURCE_REMOVE;
}

/* Blocks (running the GLib main loop, so signals still get dispatched)
 * until `getter(device)` is TRUE, or `timeout_seconds` elapses. `notify_signal`
 * must be the GObject "notify::<property>" signal matching that getter. */
static gboolean wait_for_device_bool_property(BluezDevice1 *device, const gchar *notify_signal,
                                              BluezDeviceBoolGetter getter, guint timeout_seconds) {
    if (getter(device)) {
        g_print("[wait_for_device_bool_property] Already true\n");
        return TRUE;
    }

    BoolPropertyWait w = {g_main_loop_new(NULL, FALSE), getter, FALSE};
    gulong sig_id =
        g_signal_connect(device, notify_signal, G_CALLBACK(on_bool_property_notify), &w);
    guint timeout_id = g_timeout_add_seconds(timeout_seconds, on_bool_property_timeout, &w);

    g_main_loop_run(w.loop);

    g_signal_handler_disconnect(device, sig_id);
    if (w.done)
        g_source_remove(timeout_id); /* otherwise the timeout already fired and removed itself */

    g_print("[wait_for_device_bool_property] Done?\n");
    g_main_loop_unref(w.loop);
    return w.done;
}

static gboolean wait_for_services_resolved(BluezDevice1 *device, guint timeout_seconds) {
    return wait_for_device_bool_property(device, "notify::services-resolved",
                                         bluez_device1_get_services_resolved, timeout_seconds);
}

static gboolean wait_for_connected(BluezDevice1 *device, guint timeout_seconds) {
    return wait_for_device_bool_property(device, "notify::connected", bluez_device1_get_connected,
                                         timeout_seconds);
}

/* Generic "find first object exposing interface X that matches pred".
 * `getter` returns a transfer-full proxy (or NULL if the object lacks the
 * interface); `pred` decides if it's the one we want. The returned pointer
 * is a new reference — caller must g_object_unref it. */
typedef gpointer (*ble_object_getter_t)(BluezObject *object);
typedef gboolean (*ble_object_pred_t)(gpointer proxy, gpointer user_data);

static gpointer find_existing_object(GDBusObjectManager *manager, ble_object_getter_t getter,
                                     ble_object_pred_t pred, gpointer user_data) {
    GList *objects = g_dbus_object_manager_get_objects(manager);
    gpointer found = NULL;
    for (GList *l = objects; l != NULL && found == NULL; l = l->next) {
        gpointer proxy = getter(BLUEZ_OBJECT(l->data));
        if (!proxy)
            continue;
        if (pred(proxy, user_data))
            found = proxy; /* keep the ref */
        else
            g_object_unref(proxy);
    }
    g_list_free_full(objects, g_object_unref);
    return found;
}

/* tiny adapters so we don't cast function pointers (avoids -pedantic warnings) */
static gpointer get_adapter1(BluezObject *o) {
    return bluez_object_get_adapter1(o);
}
static gpointer get_device1(BluezObject *o) {
    return bluez_object_get_device1(o);
}
static gpointer get_service1(BluezObject *o) {
    return bluez_object_get_gatt_service1(o);
}
static gpointer get_char1(BluezObject *o) {
    return bluez_object_get_gatt_characteristic1(o);
}

static gboolean match_any(gpointer p, gpointer d) {
    return TRUE;
}

static BluezAdapter1 *find_adapter(GDBusObjectManager *manager) {
    return (BluezAdapter1 *)find_existing_object(manager, get_adapter1, match_any, NULL);
}

typedef struct {
    const char *address;
} dev_match_t;

static gboolean match_device_address(gpointer p, gpointer d) {
    return g_ascii_strcasecmp(bluez_device1_get_address(BLUEZ_DEVICE1(p)),
                              ((dev_match_t *)d)->address) == 0;
}
static BluezDevice1 *find_existing_device(GDBusObjectManager *manager, const char *address) {
    dev_match_t m = {address};
    return (BluezDevice1 *)find_existing_object(manager, get_device1, match_device_address, &m);
}

typedef struct {
    const char *uuid;
} gatt_match_t;

static gboolean match_service(gpointer p, gpointer d) {
    gatt_match_t *m = d;
    BluezGattService1 *s = BLUEZ_GATT_SERVICE1(p);
    return g_strcmp0(bluez_gatt_service1_get_uuid(s), m->uuid) == 0;
}
static gboolean match_char(gpointer p, gpointer d) {
    gatt_match_t *m = d;
    BluezGattCharacteristic1 *c = BLUEZ_GATT_CHARACTERISTIC1(p);
    const gchar *uuid = bluez_gatt_characteristic1_get_uuid(c);
    return g_strcmp0(uuid, m->uuid) == 0;
}

struct ble_client {
    GDBusObjectManager *manager;
    BluezAdapter1 *adapter;
};

struct ble_device {
    GDBusObjectManager *manager;
    BluezDevice1 *device;
    char address[18]; // Bluetooth address in string format (e.g., "XX:XX:XX:XX:XX:XX")
};

/* Public API */

ble_result_t ble_client_create(ble_client_t **client) {
    GError *error = NULL;
    *client = NULL;

    ble_client_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        goto error;
    }

    ctx->manager = bluez_object_manager_client_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_NONE, BLUEZ_BUS_NAME,
        BLUEZ_OBJECT_PATH, NULL, &error);

    if (!ctx->manager) {
        goto error;
    }

    ctx->adapter = find_adapter(ctx->manager);
    if (!ctx->adapter) {
        goto error;
    }
    *client = ctx;
    return BLE_OK;

error:
    g_clear_error(&error);
    ble_client_destroy(ctx);
    *client = NULL;
    return BLE_ERROR;
}

void ble_client_destroy(ble_client_t *client) {
    if (client == NULL) {
        return;
    }

    g_clear_object(&client->adapter);
    g_clear_object(&client->manager);
    free(client);
}

ble_result_t ble_start_scan(ble_client_t *client) {
    if (!client->adapter) {
        return BLE_ERROR;
    }

    gboolean powered = bluez_adapter1_get_powered(client->adapter);
    if (!powered) {
        return BLE_ERROR;
    }

    gboolean result = bluez_adapter1_call_start_discovery_sync(client->adapter, NULL, NULL);

    return result ? BLE_OK : BLE_ERROR;
}

ble_result_t ble_stop_scan(ble_client_t *client) {
    if (!client->adapter) {
        return BLE_ERROR;
    }

    gboolean result = bluez_adapter1_call_stop_discovery_sync(client->adapter, NULL, NULL);

    return result ? BLE_OK : BLE_ERROR;
}

typedef struct {
    GMainLoop *loop;
    const char *address;
    ble_device_t *found;
} find_device_context_t;

static ble_device_t *ble_device_new(BluezDevice1 *device, GDBusObjectManager *manager) {
    ble_device_t *dev = calloc(1, sizeof(*dev));
    if (!dev) {
        return NULL;
    }
    dev->device = device;
    dev->manager = manager;
    g_strlcpy(dev->address, bluez_device1_get_address(device), sizeof(dev->address));
    return dev;
}

static gboolean on_discover_timeout(gpointer user_data) {
    find_device_context_t *ctx = (find_device_context_t *)user_data;
    g_main_loop_quit(ctx->loop);
    return G_SOURCE_REMOVE;
}

static void on_discover_object_added(GDBusObjectManager *manager, BluezObject *object,
                                     gpointer user_data) {
    find_device_context_t *ctx = (find_device_context_t *)user_data;

    BluezDevice1 *device = bluez_object_get_device1(object);
    if (!device) {
        return;
    }

    const gchar *device_address = bluez_device1_get_address(device);
    if (g_ascii_strcasecmp(device_address, ctx->address) == 0) {
        ctx->found = ble_device_new(device, manager);
        g_main_loop_quit(ctx->loop);
    } else {
        g_object_unref(device);
    }
}

ble_result_t ble_find_device(ble_client_t *client, const char *address, int timeout_ms,
                             ble_device_t **device) {
    if (client == NULL || address == NULL || device == NULL) {
        return BLE_ERROR_INVALID_ARGUMENT;
    }
    *device = NULL;

    BluezDevice1 *existing = find_existing_device(client->manager, address);
    if (existing) {
        *device = ble_device_new(existing, client->manager);
        return BLE_OK;
    }

    if (timeout_ms == 0) {
        return BLE_ERROR_NOT_FOUND;
    }

    find_device_context_t ctx = {g_main_loop_new(NULL, FALSE), address, NULL};
    gulong sig_id = g_signal_connect(client->manager, "object-added",
                                     G_CALLBACK(on_discover_object_added), &ctx);

    guint timeout_id = (timeout_ms > 0) ? g_timeout_add(timeout_ms, on_discover_timeout, &ctx) : 0;

    g_main_loop_run(ctx.loop);

    g_signal_handler_disconnect(client->manager, sig_id);
    if (timeout_id > 0 && ctx.found != NULL) {
        g_source_remove(timeout_id);
    }
    g_main_loop_unref(ctx.loop);

    if (ctx.found) {
        *device = ctx.found;
        return BLE_OK;
    }
    return BLE_ERROR_TIMEOUT;
}

ble_result_t ble_device_connect(ble_device_t *device) {
    if (!device || !device->device) {
        return BLE_ERROR_INVALID_ARGUMENT;
    }

    gboolean result = bluez_device1_call_connect_sync(device->device, NULL, NULL);
    if (!result) {
        return BLE_ERROR;
    }
    wait_for_connected(device->device, 5);
    return BLE_OK;
}

ble_result_t ble_device_disconnect(ble_device_t *device) {
    if (!device || !device->device) {
        return BLE_ERROR_INVALID_ARGUMENT;
    }

    gboolean result = bluez_device1_call_disconnect_sync(device->device, NULL, NULL);
    if (!result) {
        return BLE_ERROR;
    }
    return BLE_OK;
}

characteristic_read_result_t *ble_device_characteristic_read(ble_device_t *device,
                                                             const char *characteristic_uuid) {
    if (!device || !device->device || !characteristic_uuid) {
        return NULL;
    }
    gboolean resolved0 = bluez_device1_get_services_resolved(device->device);
    g_print("Waiting for service resolved\n");
    wait_for_services_resolved(device->device, 15);
    gboolean resolved1 = bluez_device1_get_services_resolved(device->device);

    gatt_match_t char_match = {characteristic_uuid};
    BluezGattCharacteristic1 *characteristic = (BluezGattCharacteristic1 *)find_existing_object(
        G_DBUS_OBJECT_MANAGER(device->manager), get_char1, match_char, &char_match);
    if (!characteristic) {
        g_print("Failed to find characteristic\n");
        gboolean resolved2 = bluez_device1_get_services_resolved(device->device);
        return NULL;
    }
    GVariant *value = NULL;
    GError *error = NULL;

    /* input: empty a{sv} dictionary (options for the read) */
    GVariant *options = g_variant_new("a{sv}", NULL);
    gboolean err = bluez_gatt_characteristic1_call_read_value_sync(
        characteristic, /* BluezGattCharacteristic1* you got from gdbus-codegen */
        options,        /* arg_options (a{sv}) */
        &value,         /* out_value: filled in by the call */
        NULL,           /* cancellable */
        &error);

    g_object_unref(characteristic);
    if (!value) {
        // g_clear_error(&error);
        return NULL;
    }

    gsize length;
    const uint8_t *data = g_variant_get_fixed_array(value, &length, sizeof(uint8_t));
    characteristic_read_result_t *result = malloc(sizeof(characteristic_read_result_t));
    if (!result) {
        g_variant_unref(value);
        return NULL;
    }
    result->data = malloc(length);
    if (!result->data) {
        free(result);
        g_variant_unref(value);
        return NULL;
    }
    memcpy(result->data, data, length);
    result->length = length;
    g_variant_unref(value);
    return result;
}

void ble_device_destroy(ble_device_t *device) {
    if (device == NULL) {
        return;
    }

    g_clear_object(&device->device);
    free(device);
}
