"""
Command-line interface for waveplus-reader.

Examples:
    waveplus-reader --scan
    waveplus-reader --mac AA:BB:CC:DD:EE:FF
    waveplus-reader --mac AA:BB:CC:DD:EE:FF --compact >> readings.jsonl
"""

from __future__ import annotations

import argparse
import asyncio
import json
import sys

from waveplus_reader.reader import discover_devices, read_once


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="waveplus-reader",
        description="Read current sensor values from an Airthings Wave Plus over BLE.",
    )
    parser.add_argument(
        "--mac",
        help="Bluetooth MAC address of the Wave Plus (required unless --scan is used)",
    )
    parser.add_argument(
        "--scan",
        action="store_true",
        help="Scan for nearby Wave Plus devices and print their addresses, then exit",
    )
    parser.add_argument(
        "--scan-timeout",
        type=float,
        default=10.0,
        help="Seconds to scan for when using --scan (default: 10)",
    )
    parser.add_argument(
        "--retries",
        type=int,
        default=3,
        help="Number of connection attempts before giving up (default: 3)",
    )
    parser.add_argument(
        "--compact",
        action="store_true",
        help="Print output as a single compact JSON line (handy for log files / jsonl)",
    )
    return parser


async def _run_scan(timeout: float) -> None:
    matches = await discover_devices(timeout=timeout)
    if not matches:
        print(
            "No Wave Plus devices found. Make sure it's not currently connected "
            "to your phone's Airthings app (only one BLE connection is allowed "
            "at a time on older firmware).",
            file=sys.stderr,
        )
        return
    for device, adv in matches:
        print(f"{device.address}  {device.name}  (rssi: {adv.rssi})")


def main() -> None:
    parser = build_parser()
    args = parser.parse_args()

    if args.scan:
        asyncio.run(_run_scan(args.scan_timeout))
        return

    if not args.mac:
        parser.error("--mac is required unless --scan is used")

    try:
        reading = asyncio.run(read_once(args.mac, retries=args.retries))
    except Exception as e:  # noqa: BLE001
        print(f"Error: {e}", file=sys.stderr)
        sys.exit(1)

    data = reading.to_dict()
    if args.compact:
        print(json.dumps(data))
    else:
        print(json.dumps(data, indent=2))


if __name__ == "__main__":
    main()
