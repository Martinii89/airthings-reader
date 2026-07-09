#!/usr/bin/env python3
"""
One-shot migration: import existing readings.jsonl into the Postgres
``readings`` table. Idempotent via ON CONFLICT (ts) DO NOTHING.

Run ONCE before flipping the systemd timer to DB mode:

    WAVEPLUS_DB_DSN="host=localhost port=5432 dbname=airthings user=poc password=poc" \
        python3 migrate_jsonl_to_db.py readings.jsonl

Standalone script — not part of the installed package (see AGENTS.md).
"""

from __future__ import annotations

import json
import os
import sys
from pathlib import Path

from waveplus_reader.store import connect, insert_reading
from waveplus_reader.reader import SensorReading


def parse_line(line: str) -> SensorReading | None:
    line = line.strip()
    if not line:
        return None
    try:
        d = json.loads(line)
    except json.JSONDecodeError as e:
        print(f"skip (bad json): {e}", file=sys.stderr)
        return None
    # The CLI emits exactly the SensorReading field names; build the
    # dataclass directly. Missing keys -> KeyError, which we surface.
    return SensorReading(
        timestamp=d["timestamp"],
        humidity_pct=d["humidity_pct"],
        radon_short_term_avg_bq_m3=d.get("radon_short_term_avg_bq_m3"),
        radon_long_term_avg_bq_m3=d.get("radon_long_term_avg_bq_m3"),
        temperature_c=d["temperature_c"],
        pressure_hpa=d["pressure_hpa"],
        co2_ppm=d["co2_ppm"],
        voc_ppb=d["voc_ppb"],
    )


def main() -> None:
    if not os.environ.get("WAVEPLUS_DB_DSN"):
        print("Error: set $WAVEPLUS_DB_DSN first.", file=sys.stderr)
        sys.exit(2)
    if len(sys.argv) != 2:
        print(f"Usage: {sys.argv[0]} <readings.jsonl>", file=sys.stderr)
        sys.exit(2)
    path = Path(sys.argv[1])
    if not path.exists():
        print(f"Error: {path} not found", file=sys.stderr)
        sys.exit(2)

    inserted = 0
    skipped = 0
    with connect() as conn, path.open("r", encoding="utf-8") as f:
        for lineno, raw in enumerate(f, 1):
            r = parse_line(raw)
            if r is None:
                skipped += 1
                continue
            try:
                with conn.cursor() as cur:
                    # Use the same SQL as store.insert_reading; we call it
                    # directly here to count rows affected per line.
                    from waveplus_reader.store import _INSERT_SQL
                    cur.execute(
                        _INSERT_SQL,
                        (
                            r.timestamp,
                            r.humidity_pct,
                            r.radon_short_term_avg_bq_m3,
                            r.radon_long_term_avg_bq_m3,
                            r.temperature_c,
                            r.pressure_hpa,
                            r.co2_ppm,
                            r.voc_ppb,
                        ),
                    )
                    if cur.rowcount and cur.rowcount > 0:
                        inserted += 1
                    else:
                        skipped += 1
            except Exception as e:
                print(f"line {lineno}: {e}", file=sys.stderr)
                skipped += 1
    print(f"done: inserted={inserted} skipped(conFLICT/bad)={skipped}")


if __name__ == "__main__":
    main()