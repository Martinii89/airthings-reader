# waveplus_bridge

Starter ESP-IDF project for the Seeed XIAO ESP32-C6: wakes up, reads current
values from an Airthings Wave Plus over BLE (NimBLE central role), POSTs them
as JSON to your own HTTP API over WiFi, then deep-sleeps until the next poll.

## Layout

```
main/
  app_config.h    <- fill in WiFi/API/device details here
  wifi_sta.c/.h   <- WiFi station connect/disconnect
  ble_waveplus.c/.h <- NimBLE central: scan, connect, read characteristic
  http_post.c/.h  <- esp_http_client JSON POST
  main.c          <- ties it together, deep sleep loop
```

## Before building

1. Install ESP-IDF (v5.x recommended for C6/RISC-V support) and `. export.sh`
   it into your shell, per Espressif's getting-started docs.
2. Edit `main/app_config.h`:
   - `WIFI_SSID` / `WIFI_PASS`
   - `WAVEPLUS_MAC_ADDR` - get this from your existing `waveplus_reader`
     bleak-based scan, or `bluetoothctl scan` on Fedora.
   - `API_ENDPOINT_URL` / `API_BEARER_TOKEN`
3. `idf.py set-target esp32c6`
4. `idf.py build`
5. `idf.py -p /dev/ttyACM0 flash monitor` (hold BOOT while plugging in if it
   doesn't auto-enter download mode - same procedure as the Arduino IDE flow)

## Known gaps to close before this is production-solid

This is a skeleton, not a tested build - I don't have a way to compile it
against a real esp-idf toolchain in this environment, so treat the following
as the places most likely to need fixing:

- **`ble_waveplus.c` UUID bytes**: `WAVEPLUS_SERVICE_UUID` is hardcoded as
  reversed bytes into a `BLE_UUID128_INIT`. Verify the byte order matches
  what your esp-idf version's NimBLE expects (a UUID mismatch will just
  silently fail service discovery, not throw a build error).
- **`parse_waveplus_payload()`**: the field layout (offsets, scaling factors)
  is written from the commonly-referenced community struct, not verified
  against your device. Your `waveplus_reader` (bleak) `struct.unpack` call is
  ground truth here - port the exact format string over.
- **Error handling / retries**: right now a failed BLE read or WiFi connect
  just skips that cycle and goes back to sleep. You'll probably want a retry
  or a backoff before you trust this unattended for weeks at a time.
- **Secrets in source**: `WIFI_PASS` and `API_BEARER_TOKEN` are plaintext in
  `app_config.h`. Fine for getting it working; move them to NVS or a
  `Kconfig.projbuild` menuconfig entry before this goes long-term on the
  device.
- **BLE/WiFi coexistence timing**: the code does BLE first, then WiFi -
  sequential, not concurrent, which sidesteps most coexistence issues, but
  if you later want to keep a BLE connection open while doing WiFi work,
  budget time to tune `esp_coex` settings.

Compare `ble_waveplus.c` against `$IDF_PATH/examples/bluetooth/nimble/blecent`
in your esp-idf install - that's the authoritative, actually-tested reference
for the async GAP/GATT callback pattern this was simplified from.
