# waveplus-reader

Read current sensor values (radon, CO2, VOC, temperature, humidity, pressure)
from an Airthings Wave Plus over Bluetooth Low Energy, without needing the
official phone app.

Built on [bleak](https://github.com/hbldh/bleak), which talks to BlueZ on
Linux, so this works well on Fedora and other Linux distros. It should also
run on macOS and Windows since bleak is cross-platform, but this project is
written and tested with a Linux target in mind.

- Python 3.10+
- A Bluetooth adapter with BLE support
- An Airthings Wave Plus
- The dashboard running (a `docker compose up -d` POC brings up Postgres + the
  TanStack Start dashboard; the CLI/tray are HTTP clients of its API; see
  "Dashboard / API mode" below).

On Fedora, make sure BlueZ is installed and running:

```bash
sudo dnf install bluez bluez-tools
sudo systemctl enable --now bluetooth
```

## Install

Clone or copy this folder, then install with pip in a virtual environment:

```bash
cd waveplus-reader
python3 -m venv .venv
source .venv/bin/activate
pip install -e .
```

This installs a `waveplus-reader` command inside the virtualenv.

### Alternative: uv

If you use [uv](https://docs.astral.sh/uv/) instead of pip:

```bash
cd waveplus-reader
uv venv
uv pip install -e .
```

## Usage

### 1. Find your device's MAC address

```bash
waveplus-reader --scan
```

This lists nearby devices advertising as `Airthings Wave+`. If nothing shows
up, make sure the Wave Plus isn't currently connected to your phone's
Airthings app — older firmware only allows one active BLE connection at a
time, so an open app connection will block this script from seeing it.

### 2. Read a sensor snapshot

```bash
waveplus-reader --mac AA:BB:CC:DD:EE:FF
```

Output:

```json
{
  "timestamp": "2026-07-08T14:32:01+00:00",
  "humidity_pct": 41.5,
  "radon_short_term_avg_bq_m3": 22,
  "radon_long_term_avg_bq_m3": 19,
  "temperature_c": 21.34,
  "pressure_hpa": 1008.2,
  "co2_ppm": 612.0,
  "voc_ppb": 145.0
}
```

Use `--compact` to print single-line JSON. The CLI still prints JSON to
stdout even when forwarding to the API (useful for a tail/mirror), but the
dashboard's `readings` table is the source of truth.

```bash
waveplus-reader --mac AA:BB:CC:DD:EE:FF --compact
```

Full options:

```bash
waveplus-reader --help
```

## Dashboard / API mode

The TanStack Start dashboard (`dashboard/`) owns the database — its server
functions/HTTP API are the only thing that talk to Postgres. The CLI reads
the device over BLE, prints JSON to stdout, and POSTs each reading to the
dashboard's API; the tray polls `GET /api/readings/latest` and "Refresh now"
POSTs an on-demand reading back. There is no DB driver in the Python package.

Configuration (the dashboard URL and an API key) is read from a `.env` file
via `--env-file`, or from the real environment. Copy `.env.example` to
`.env` at the repo root and fill in:

```
WAVEPLUS_API_URL=http://localhost:3000
WAVEPLUS_API_KEY=<the same key set on the dashboard>
```

### POC: Postgres + dashboard in Docker

```bash
docker compose up -d          # starts Postgres + the TanStack Start dashboard
# dashboard: http://localhost:3000  (WAVEPLUS_API_KEY=dev-key-change-me by default)
waveplus-reader --mac AA:BB:CC:DD:EE:FF --compact    # forwards + prints JSON
```

### Resiliency / buffer

A POST that exhausts its retries is appended to `readings.jsonl` (a
write-behind buffer, not a store) instead of being dropped. Drain it later
through the same idempotent endpoint — `ON CONFLICT (ts) DO NOTHING` on the
server makes duplicate re-POSTs a no-op, so replay is safe to run repeatedly:

```bash
waveplus-reader --replay     # drains local readings.jsonl back to the API
```

## Running on a schedule

The device refreshes most sensor values every 5 minutes and radon once an
hour, so polling more often than that doesn't get you fresher data.

This repo includes systemd user units in `systemd/` that poll every 10
minutes and are resilient to the laptop being asleep (a missed run fires as
soon as the machine wakes, via `Persistent=true`) — this is more reliable
than cron for a laptop that isn't always on.

To set it up:

```bash
mkdir -p ~/.config/systemd/user
cp systemd/waveplus.service systemd/waveplus.timer ~/.config/systemd/user/
```

Edit `~/.config/systemd/user/waveplus.service` and:
- replace `AA:BB:CC:DD:EE:FF` with your device's MAC address
- point `--env-file` at your `.env` (holding `WAVEPLUS_API_URL` + `WAVEPLUS_API_KEY`)
- confirm the `.venv/bin/waveplus-reader` path matches where you installed this project

Then enable it:

```bash
systemctl --user daemon-reload
systemctl --user enable --now waveplus.timer
```

Check it's working:

```bash
systemctl --user list-timers waveplus.timer
journalctl --user -u waveplus.service -f    # shows compact JSON + any API/buffer messages
```

## Tray app (optional)

`waveplus-tray` is a system-tray viewer that polls the dashboard API for the
latest reading and shows it in the panel tray: icon color reflects the worst
of CO2/radon (green/amber/red), the context menu lists every value, and
"Refresh now" does an on-demand BLE read and POSTs the result to the same
API. Polling still runs via the systemd timer above — the tray is just a
viewer, so data collection survives the tray not running.

Install with the `tray` extra (adds PySide6):

```bash
uv pip install -e ".[tray]"
```

Run it (config is read from a `.env` file via `--env-file`):

```bash
waveplus-tray --mac AA:BB:CC:DD:EE:FF --env-file /path/to/.env
```

The MAC is only used by "Refresh now"; if omitted it can also be set via
the `WAVEPLUS_MAC` environment variable. `WAVEPLUS_API_URL` and
`WAVEPLUS_API_KEY` are required — without them the tray refuses to start.

### Autostart on login

Copy `autostart/waveplus-tray.desktop` to `~/.config/autostart/`, then
edit the `Exec=` line: replace `/home/USER` with your home directory and
`AA:BB:CC:DD:EE:FF` with your device's MAC, and point `--env-file` at your
`.env`.

### GNOME note

Fedora Workstation ships GNOME, which has no native system tray. Install
the "AppIndicator and KStatusNotifierItem Support" extension from
extensions.gnome.org, or use the KDE spin — otherwise the icon won't
appear. On KDE/Sway/Hyprland it works out of the box.

## How it works

The Wave Plus exposes its current sensor values as a single GATT
characteristic (`b42e2a68-ade7-11e4-89d3-123b93f75cba`) containing a packed
20-byte struct. `src/waveplus_reader/reader.py` unpacks that struct into a
`SensorReading` with humidity, radon (short and long term average), 
temperature, pressure, CO2, and VOC.

This characteristic and its layout were documented by Airthings themselves
in their [waveplus-reader](https://github.com/Airthings/waveplus-reader)
reference script, and confirmed independently by several community projects.

## Project layout

```
waveplus-reader/
├── docker-compose.yml      # Postgres + dashboard POC (docker compose up -d)
├── pyproject.toml          # build system (hatchling) + dependencies
├── README.md
├── .gitignore
├── .env.example            # template for WAVEPLUS_API_URL + WAVEPLUS_API_KEY
├── dashboard/             # TanStack Start dashboard (owns the DB via Drizzle)
│   ├── drizzle/            # generated SQL migrations (source of truth: src/db/schema.ts)
│   ├── Dockerfile
│   ├── vite.config.ts      # Nitro node-server preset
│   └── src/
│       ├── db/             # schema.ts (Drizzle), client.ts, migrate.ts
│       ├── lib/            # auth.ts (X-API-Key), schemas.ts (wire payload)
│       └── routes/api/readings/   # POST /api/readings, GET /api/readings/latest
├── src/waveplus_reader/
│   ├── __init__.py
│   ├── reader.py           # BLE scanning + GATT read + struct decoding
│   ├── cli.py              # argparse CLI, entry point
│   ├── api.py              # HTTP client for the dashboard API (POST / GET / replay)
│   └── tray.py             # (optional) PySide6 system-tray viewer (polls the API)
├── systemd/
│   ├── waveplus.service
│   └── waveplus.timer
└── autostart/
    └── waveplus-tray.desktop  # copy to ~/.config/autostart/ for login launch
```

## Troubleshooting

- **`--scan` finds nothing**: turn off Bluetooth on your phone (or close the
  Airthings app) — the device may be tied up in an existing connection.
- **Connection errors / timeouts**: BLE connections to these devices are a
  bit flaky in general; the script retries automatically (`--retries`,
  default 3). If it consistently fails, try moving closer to the device.
- **`bleak` install issues**: make sure `bluez` is installed and the
  `bluetooth` service is running (`systemctl status bluetooth`).
