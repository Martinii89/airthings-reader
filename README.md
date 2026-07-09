# waveplus-reader

Read current sensor values (radon, CO2, VOC, temperature, humidity, pressure)
from an Airthings Wave Plus over Bluetooth Low Energy, without needing the
official phone app.

Built on [bleak](https://github.com/hbldh/bleak), which talks to BlueZ on
Linux, so this works well on Fedora and other Linux distros. It should also
run on macOS and Windows since bleak is cross-platform, but this project is
written and tested with a Linux target in mind.

- Python 3.9+
- A Bluetooth adapter with BLE support
- An Airthings Wave Plus
- Postgres for persistent storage (a `docker compose up -d` POC config is
  included; see "Database mode" below)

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

Use `--compact` to print single-line JSON, which is convenient for appending
to a `.jsonl` log file:

```bash
waveplus-reader --mac AA:BB:CC:DD:EE:FF --compact >> readings.jsonl
```

Full options:

```bash
waveplus-reader --help
```

## Database mode

By default (no `$WAVEPLUS_DB_DSN`) the CLI just prints JSON to stdout —
useful for piping into a file or debugging. When `$WAVEPLUS_DB_DSN` is set
(a libpq conninfo string), each reading is also persisted to a `readings`
table in Postgres. This is the recommended mode: the database is the
source of truth, the tray reads from it, and trend views are available
via the `readings_hourly` / `readings_daily` rollup views.

### POC: Postgres in Docker

```bash
docker compose up -d          # starts Postgres 16, loads sql/01-schema.sql
export WAVEPLUS_DB_DSN="host=localhost port=5432 dbname=airthings user=poc password=poc"
waveplus-reader --mac AA:BB:CC:DD:EE:FF --compact   # persists + prints JSON
```

Query trends directly:

```sql
SELECT hour, round(temperature_c,1), round(co2_ppm), max(radon_sta) AS radon
FROM readings_hourly ORDER BY hour DESC LIMIT 24;
```

### Migrating existing `readings.jsonl`

If you have an existing `readings.jsonl` from the old jsonl-only mode, import
it once before switching the timer to DB mode:

```bash
WAVEPLUS_DB_DSN="..." python3 migrate_jsonl_to_db.py readings.jsonl
```

The script is idempotent (`ON CONFLICT (ts) DO NOTHING`), so re-running it
is safe.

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
- set `WAVEPLUS_DB_DSN` to your Postgres conninfo
- confirm the `.venv/bin/waveplus-reader` path matches where you installed this project

Then enable it:

```bash
systemctl --user daemon-reload
systemctl --user enable --now waveplus.timer
```

Check it's working:

```bash
systemctl --user list-timers waveplus.timer
journalctl --user -u waveplus.service -f    # shows compact JSON + any DB errors
```

## Tray app (optional)

`waveplus-tray` is a system-tray viewer that reads the latest row from the
`readings` table in Postgres and shows it in the panel tray: icon color
reflects the worst of CO2/radon (green/amber/red), the context menu lists
every value, and "Refresh now" does an on-demand BLE read and inserts the
result into the same table. Polling still runs via the systemd timer above
— the tray is just a viewer, so data collection survives the tray not
running.

Install with the `tray` extra (adds PySide6):

```bash
uv pip install -e ".[tray]"
```

Run it (the DSN is read from `$WAVEPLUS_DB_DSN`):

```bash
WAVEPLUS_DB_DSN="host=localhost port=5432 dbname=airthings user=poc password=poc" \
    waveplus-tray --mac AA:BB:CC:DD:EE:FF
```

The MAC is only used by "Refresh now"; if omitted it can also be set via
the `WAVEPLUS_MAC` environment variable. `$WAVEPLUS_DB_DSN` is required —
without it the tray refuses to start (it no longer falls back to a
`readings.jsonl` file).

### Autostart on login

Copy `autostart/waveplus-tray.desktop` to `~/.config/autostart/`, then
edit the `Exec=` line: replace `/home/USER` with your home directory and
`AA:BB:CC:DD:EE:FF` with your device's MAC. Ensure `$WAVEPLUS_DB_DSN` is
set in your session (e.g. via `~/.config/environment.d/airthings.conf`).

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
├── docker-compose.yml      # Postgres POC (docker compose up -d)
├── migrate_jsonl_to_db.py  # one-shot: import old readings.jsonl into the DB
├── pyproject.toml          # build system (hatchling) + dependencies
├── README.md
├── .gitignore
├── sql/
│   └── 01-schema.sql       # reads table + hourly/daily rollup views
├── src/waveplus_reader/
│   ├── __init__.py
│   ├── reader.py           # BLE scanning + GATT read + struct decoding
│   ├── cli.py              # argparse CLI, entry point
│   ├── store.py           # Postgres access (insert / fetch_latest), isolated
│   └── tray.py             # (optional) PySide6 system-tray viewer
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
