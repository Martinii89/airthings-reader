"""
Core logic for talking to an Airthings Wave Plus over BLE.

Uses bleak, which wraps BlueZ on Linux (and CoreBluetooth / WinRT on
other platforms, though this project is written with a Linux/Fedora
target in mind).
"""

from __future__ import annotations

import asyncio
import struct
import sys
from dataclasses import dataclass, asdict
from datetime import datetime, timezone
from typing import Optional

from bleak import BleakClient, BleakScanner
from bleak.backends.device import BLEDevice
from bleak.backends.scanner import AdvertisementData

# GATT characteristic UUID that exposes the current sensor values
CURRENT_VALUES_UUID = "b42e2a68-ade7-11e4-89d3-123b93f75cba"

# Airthings Wave Plus advertises with this name prefix
DEVICE_NAME_PREFIX = "Airthings Wave+"


@dataclass
class SensorReading:
    timestamp: str
    humidity_pct: float
    radon_short_term_avg_bq_m3: Optional[int]
    radon_long_term_avg_bq_m3: Optional[int]
    temperature_c: float
    pressure_hpa: float
    co2_ppm: float
    voc_ppb: float

    def to_dict(self) -> dict:
        return asdict(self)


class UnsupportedPayloadVersion(RuntimeError):
    pass


def decode_sensor_data(raw: bytes) -> SensorReading:
    """
    Unpacks the 20-byte payload from the current-values characteristic.
    Layout (little-endian): version, humidity, unused, unused,
    radon_sta, radon_lta, temperature, pressure, co2, voc, unused, unused
    """
    fields = struct.unpack("<BBBBHHHHHHHH", raw)

    version = fields[0]
    if version != 1:
        raise UnsupportedPayloadVersion(f"Unsupported payload version: {version}")

    def radon_or_na(value: int) -> Optional[int]:
        return value if 0 <= value <= 16383 else None

    return SensorReading(
        timestamp=datetime.now(timezone.utc).isoformat().replace("+00:00", "Z"),
        humidity_pct=fields[1] / 2.0,
        radon_short_term_avg_bq_m3=radon_or_na(fields[4]),
        radon_long_term_avg_bq_m3=radon_or_na(fields[5]),
        temperature_c=fields[6] / 100.0,
        pressure_hpa=fields[7] / 50.0,
        co2_ppm=float(fields[8]),
        voc_ppb=float(fields[9]),
    )


async def discover_devices(
    timeout: float = 3.0,
) -> list[tuple[BLEDevice, AdvertisementData]]:
    """Scan for nearby Wave Plus devices and return (device, adv) pairs."""
    print(
        f"Scanning for {timeout:.0f}s for devices named '{DEVICE_NAME_PREFIX}*'...",
        file=sys.stderr,
    )
    discovered = await BleakScanner.discover(
        timeout=timeout,
        return_adv=True,
    )
    print(f"Found {len(discovered)} BLE devices, filtering for Wave Plus...")
    for device, adv in discovered.values():
        if not device.address.startswith("F4"):
            continue
        print(f"--\nName: {device.name}\nAddress: {device.address}\nDetails: {device.details}\nAdvertisement: {adv}", file=sys.stderr)
        try:
            async with BleakClient(device.address) as client:
                if not client.is_connected:
                    await client.connect()
                print(f"Client: {client.name}\n {client}", file=sys.stderr)
        except Exception as e:
            print(f"Failed to connect to {device.name} ({device.address}): {e}", file=sys.stderr)
    return [
        (device, adv)
        for device, adv in discovered.values()
        if device.name and device.name.startswith(DEVICE_NAME_PREFIX)
    ]


async def read_once(mac: str, retries: int = 3, connect_timeout: float = 15.0) -> SensorReading:
    """
    Connect to the device at `mac` and read a single sensor snapshot.
    Retries on failure since BLE connections are somewhat flaky, especially
    if the device was recently talking to another client (e.g. the phone app).
    """
    last_err: Optional[Exception] = None
    for attempt in range(1, retries + 1):
        try:
            async with BleakClient(mac, timeout=connect_timeout) as client:
                raw = await client.read_gatt_char(CURRENT_VALUES_UUID)
                return decode_sensor_data(raw)
        except Exception as e:  # noqa: BLE001 - we want to retry on anything and report it
            last_err = e
            print(f"Attempt {attempt}/{retries} failed: {e}", file=sys.stderr)
            if attempt < retries:
                await asyncio.sleep(2)
    raise RuntimeError(f"Could not read device after {retries} attempts: {last_err}")
