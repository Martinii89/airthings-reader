"""
Command-line interface for waveplus-reader.

Reads current sensor values from an Airthings Wave Plus over BLE and forwards
them to the dashboard API (the single owner of the database). The JSON is
still printed to stdout so a redirect can tail/mirror it, but the API is the
source of truth.

Examples:
    waveplus-reader --scan
    waveplus-reader --mac AA:BB:CC:DD:EE:FF
    waveplus-reader --mac AA:BB:CC:DD:EE:FF --compact >> readings.jsonl
    waveplus-reader --replay          # drain the local buffer back to the API
    waveplus-reader --verify          # check the API endpoint + key, then exit

Config (the API URL and key) is read from a .env file. The systemd timer points
--env-file at the repo .env; see systemd/waveplus.service.
"""

from __future__ import annotations

import argparse
import asyncio
import json
import sys
from pathlib import Path

from waveplus_common import api
from waveplus_reader.reader import discover_devices, read_once


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="waveplus-reader",
        description="Read sensor values from an Airthings Wave Plus over BLE "
        "and forward them to the dashboard API.",
    )
    parser.add_argument(
        "--mac",
        help="Bluetooth MAC address of the Wave Plus (required unless --scan, "
        "--replay, or --verify is used)",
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
        help="Connection attempts before giving up (default: 3)",
    )
    parser.add_argument(
        "--compact",
        action="store_true",
        help="Print output as a single compact JSON line (handy for log files)",
    )
    parser.add_argument(
        "--replay",
        action="store_true",
        help="Drain the local readings.jsonl buffer back to the API, then exit",
    )
    parser.add_argument(
        "--verify",
        action="store_true",
        help="Check the API endpoint and key by fetching the latest reading, then exit",
    )
    parser.add_argument(
        "--env-file",
        default=None,
        help=(
            "Path to a .env file holding WAVEPLUS_API_URL and WAVEPLUS_API_KEY. "
            "Default: python-dotenv looks for .env from the CWD upward. Pass "
            "'' to skip file loading and use the real environment only."
        ),
    )
    parser.add_argument(
        "--api-url",
        default=None,
        help=f"Override $WAVEPLUS_API_URL (default: env / .env).",
    )
    parser.add_argument(
        "--api-key",
        default=None,
        help=f"Override $WAVEPLUS_API_KEY (default: env / .env).",
    )
    parser.add_argument(
        "--buffer",
        type=Path,
        default=None,
        help="Local fallback buffer when the API is unreachable (default: readings.jsonl).",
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

    # --replay and --verify connect to the API but do no BLE work.
    if args.replay or args.verify:
        api.load_env(args.env_file)
        try:
            cfg = api.ApiConfig.from_env(
                url=args.api_url, key=args.api_key, buffer_path=args.buffer
            )
        except RuntimeError as e:
            print(f"Error: {e}", file=sys.stderr)
            sys.exit(2)

        if args.replay:
            sent, remaining = api.replay_jsonl(cfg)
            print(f"replay: sent={sent} remaining={remaining}")
            return

        # --verify: a successful latest-reading fetch proves the endpoint and key.
        try:
            latest = api.get_latest(cfg)
        except Exception as e:  # noqa: BLE001 - any HTTP error means verification failed
            print(f"verify: failed to reach {cfg.url}/api/readings/latest: {e}", file=sys.stderr)
            sys.exit(2)
        if latest is None:
            print(f"verify: ok (endpoint {cfg.url} reachable, key accepted; no readings stored yet)")
        else:
            print(f"verify: ok (endpoint {cfg.url} reachable, key accepted; latest ts={latest.get('ts')})")
        return

    if not args.mac:
        parser.error("--mac is required unless --scan, --replay, or --verify is used")

    # Build the API config *before* the BLE read so a misconfigured env fails
    # fast with a clear message instead of after a (slow, flaky) BLE attempt.
    api.load_env(args.env_file)
    try:
        cfg = api.ApiConfig.from_env(
            url=args.api_url, key=args.api_key, buffer_path=args.buffer
        )
    except RuntimeError as e:
        print(f"Error: {e}", file=sys.stderr)
        sys.exit(2)

    try:
        reading = asyncio.run(read_once(args.mac, retries=args.retries))
    except Exception as e:  # noqa: BLE001
        print(f"Error: {e}", file=sys.stderr)
        sys.exit(1)

    # Always print the reading to stdout (mirror/tail); the API is the source
    # of truth. A failed POST is non-fatal: post_reading buffers to readings.jsonl
    # so --replay can re-send it later.
    data = reading.to_dict()
    print(json.dumps(data) if args.compact else json.dumps(data, indent=2))

    try:
        delivered = api.post_reading(cfg, reading, retries=args.retries)
    except Exception as e:  # noqa: BLE001 - never crash the timer; post_reading buffers
        print(f"Error forwarding to API: {e}", file=sys.stderr)
        sys.exit(2)
    if not delivered:
        sys.exit(2)


if __name__ == "__main__":
    main()