# AGENTS.md

Compact guidance for agents working in this repo. Read `README.md` for the
user-facing overview; this file flags things that are easy to get wrong.

## Toolchain & commands

- Python **3.10+** (pyproject's `requires-python = ">=3.10"` is the source of
  truth; the README says 3.9 — trust pyproject).
- No test suite, lint, typecheck, or formatter is configured. There is nothing
  to run for verification beyond executing the CLI commands below. Do not
  invent `pytest`/`ruff` workflows.
- Three Python packages, each with its own `pyproject.toml` (hatchling, src
  layout). Install all in the same virtualenv; `common` must go first since
  both `reader` and `tray` depend on it:
  - `common/`: `pip install -e common` (or `uv pip install -e common`) — provides
    `waveplus-common` (shared `SensorReading` model, `api` client, `thresholds`;
    no BLE / PySide6 dependency).
  - `reader/`: `pip install -e reader` (or `uv pip install -e reader`) — provides
    `waveplus-reader` (depends on `waveplus-common`).
  - `tray/`: `pip install -e tray` (or `uv pip install -e tray`) — provides
    `waveplus-tray` (depends on `waveplus-common`; PySide6 is a hard dependency).
- Two console scripts (defined in each package's `pyproject.toml [project.scripts]`):
  - `waveplus-reader` -> `waveplus_reader.cli:main`
  - `waveplus-tray`   -> `waveplus_tray.tray:main`
- `common` source lives under `common/src/waveplus_common/`; reader source under
  `reader/src/waveplus_reader/`; tray source under `tray/src/waveplus_tray/`.
  Import as `waveplus_common`, `waveplus_reader`, `waveplus_tray` — never with a
  `src.` prefix.
- `python-dotenv` is a runtime dependency (CLI and tray read their API
  endpoint + key from a `.env` file). There is **no** DB driver here anymore —
  nothing in this package talks to Postgres directly. The dashboard
  (`dashboard/`, TanStack Start + Drizzle) owns the database behind its HTTP
  API; the CLI and tray are clients of it. `waveplus_common/api.py` is the only
  module that should issue HTTP requests to the API — `cli.py`/`tray.py` go
  through `api`.

## Quick checks

```bash
docker compose up -d                         # start Postgres + dashboard (schema owned by Drizzle)
waveplus-reader --scan                       # find device MAC (BLE must be on, phone app must be closed)
waveplus-reader --mac AA:BB:CC:DD:EE:FF      # one reading, pretty JSON + POSTed to the API
waveplus-reader --mac AA:BB:CC:DD:EE:FF --compact  # same, compact JSON stdout + API POST
waveplus-reader --replay                     # drain the local readings.jsonl buffer back to the API
waveplus-tray                                 # tray polls the API; set WAVEPLUS_API_URL/WAVEPLUS_API_KEY in .env
```

## Architecture gotchas

- **One DB layer, in the dashboard.** The TanStack Start dashboard
  (`dashboard/`) is the *only* thing that talks to Postgres, via Drizzle. The
  systemd user timer runs `waveplus-reader`, which does a BLE read and POSTs
  the reading to the API; `waveplus-tray` is *only a viewer* that polls
  `GET /api/readings/latest` on a 30s `QTimer`. The tray never talks to the
  device (no BLE, no `--mac`) — data collection is owned by the reader, so the
  display survives the tray not running. Don't add a second data store and
  don't give the Python side a DB driver — go through `waveplus_common/api.py`.
- **Write-behind buffer, not a store.** A POST that exhausts its retries is
  appended to `readings.jsonl` (a *buffer*, not the source of truth), and
  `waveplus-reader --replay` drains that file back through the same idempotent
  endpoint (`ON CONFLICT (ts) DO NOTHING`, so re-POSTing is a no-op). The CLI
  still prints JSON to stdout as a tail/mirror, but jsonl is now only written
  on POST failure. Without `WAVEPLUS_API_URL`/`WAVEPLUS_API_KEY` the CLI
  refuses to persist (no legacy DB mode) and the tray refuses to start. Config
  comes from a `.env` file via `--env-file`; either the dashboard is reachable
  or the reading is buffered for replay.
- **`reader.py:discover_devices` currently contains leftover debug code** — it
  prints F4-prefix devices to stderr and opens throwaway `BleakClient`
  connections during a *scan*. This is not production-quality; if you touch
  scanning, expect this and clean it up rather than assuming it's intentional.
- **Sensor payload decoding** (`reader.py:decode_sensor_data`): unpacks a 20-byte
  little-endian struct from GATT char `b42e2a68-ade7-11e4-89d3-123b93f75cba`,
  asserts `version == 1`. Radon fields are `None` when outside `0..16383`
  (the device's N/A marker) — preserve that, don't coerce to 0 or skip the row.
- Device refresh cadence: non-radon sensors every 5 min, radon hourly. Polling
  faster than ~10 min gains nothing; the timer in `reader/systemd/waveplus.timer` is
  `OnCalendar=*:0/10` with `Persistent=true` (catches up after sleep).

## Per-installation files you must edit

These files ship with a **hardcoded MAC** (`F4:60:77:75:7D:E2`) and absolute
paths to this user's home. They are templates, not runnable defaults:
- `reader/systemd/waveplus.service` — `ExecStart=...--mac AA:BB:... --env-file .../.env`
  (reads `WAVEPLUS_API_URL`/`WAVEPLUS_API_KEY` from `.env`)
- `tray/autostart/waveplus-tray.desktop` — `Exec=.../waveplus-tray --mac ...
  --env-file .../.env` (same `.env`)

When changing behavior here, don't bake in a different MAC; leave the
placeholder pattern (`AA:BB:CC:DD:EE:FF`) so users can substitution.

## Platform / BLE quirks

- Linux only in practice (BlueZ via bleak). Requires `bluez` + running
  `bluetooth` service. `--scan` returning empty usually means the phone app
  is holding the single allowed BLE connection (older firmware limit).
- GNOME (Fedora Workstation default) has no native tray; the AppIndicator
  extension is required for `waveplus-tray` to show. KDE/Sway/Hyprland work
  out of the box.
- `readings.jsonl` and `errors.log` are gitignored — they are runtime outputs,
  not committed fixtures.

## Conventions

- Keep code single-file per concern (`reader.py`, `cli.py`, `tray.py`,
  `api.py`, `thresholds.py`, `models.py`); the project deliberately avoids
  packaging frameworks beyond hatchling. The shared model, thresholds, and API
  client live in the `waveplus-common` package so the tray (a pure viewer) can
  import them without pulling in bleak. HTTP access to the API is isolated in
  `waveplus_common/api.py` — don't issue HTTP requests from
  `reader.py`/`cli.py`/`tray.py`; go through `api`. The tray lives in its own
  package (`tray/src/waveplus_tray/`) and does *no* BLE — it only polls the API.
- CLI output is JSON; `--compact` emits one line per reading for jsonl. The
  CLI still prints JSON to stdout even when persisting (useful for redirect to
  `readings.jsonl` as a tail/mirror or for debugging), but the *source of
  truth* is the dashboard's `readings` table. Don't add human-readable table
  output without preserving JSON mode.
- `WAVEPLUS_API_URL` / `WAVEPLUS_API_KEY` env vars (or a `.env` file via
  `--env-file`) configure the API endpoint and auth; the CLI requires them to
  persist and the tray requires them to start.