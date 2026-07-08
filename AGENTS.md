# AGENTS.md

Compact guidance for agents working in this repo. Read `README.md` for the
user-facing overview; this file flags things that are easy to get wrong.

## Toolchain & commands

- Python **3.10+** (pyproject's `requires-python = ">=3.10"` is the source of
  truth; the README says 3.9 — trust pyproject).
- No test suite, lint, typecheck, or formatter is configured. There is nothing
  to run for verification beyond executing the CLI commands below. Do not
  invent `pytest`/`ruff` workflows.
- Install (editable, src layout): `pip install -e .` (or `uv pip install -e .`).
- Tray extra (adds PySide6): `pip install -e ".[tray]"` — needed before
  `waveplus-tray` will import.
- Two console scripts (defined in `pyproject.toml [project.scripts]`):
  - `waveplus-reader` -> `waveplus_reader.cli:main`
  - `waveplus-tray`   -> `waveplus_reader.tray:main`
- Source lives under `src/waveplus_reader/` (hatchling packages=["src/waveplus_reader"]).
  Import as `waveplus_reader`, not `src.waveplus_reader`.

## Quick checks

```bash
waveplus-reader --scan                       # find device MAC (BLE must be on, phone app must be closed)
waveplus-reader --mac AA:BB:CC:DD:EE:FF      # one reading, pretty JSON
waveplus-reader --mac AA:BB:CC:DD:EE:FF --compact >> readings.jsonl
waveplus-tray --mac AA:BB:CC:DD:EE:FF --readings readings.jsonl
```

## Architecture gotchas

- **Two separate runtime paths share one log file.** The systemd user timer
  runs `waveplus-reader --compact` and appends to `readings.jsonl`; `waveplus-tray`
  is *only a viewer* that watches that file via `QFileSystemWatcher` (+ a 30s
  poll backstop). "Refresh now" in the tray does its own BLE read on a
  background `QThread` and appends to the *same* file so the display source of
  truth stays single. Don't add a second data store.
- **`reader.py:discover_devices` currently contains leftover debug code** — it
  prints F4-prefix devices to stderr and opens throwaway `BleakClient`
  connections during a *scan*. This is not production-quality; if you touch
  scanning, expect this and clean it up rather than assuming it's intentional.
  `debug.py` at the repo root is a standalone manual inspection script (also
  F4-MAC filtered), not part of the installed package — keep it out of import
  paths.
- **Sensor payload decoding** (`reader.py:decode_sensor_data`): unpacks a 20-byte
  little-endian struct from GATT char `b42e2a68-ade7-11e4-89d3-123b93f75cba`,
  asserts `version == 1`. Radon fields are `None` when outside `0..16383`
  (the device's N/A marker) — preserve that, don't coerce to 0 or skip the row.
- Device refresh cadence: non-radon sensors every 5 min, radon hourly. Polling
  faster than ~10 min gains nothing; the timer in `systemd/waveplus.timer` is
  `OnCalendar=*:0/10` with `Persistent=true` (catches up after sleep).

## Per-installation files you must edit

These files ship with a **hardcoded MAC** (`F4:60:77:75:7D:E2`) and absolute
paths to this user's home. They are templates, not runnable defaults:
- `systemd/waveplus.service` — `ExecStart=...--mac AA:BB:...`, `StandardOutput=append:...readings.jsonl`
- `autostart/waveplus-tray.desktop` — `Exec=.../waveplus-tray --mac ... --readings ...`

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

- Keep code single-file per concern (`reader.py`, `cli.py`, `tray.py`); the
  project deliberately avoids packaging frameworks beyond hatchling.
- CLI output is JSON; `--compact` emits one line per reading for jsonl. Don't
  add human-readable table output without preserving JSON mode.
- `WAVEPLUS_MAC` env var is the fallback for `--mac` in the tray.