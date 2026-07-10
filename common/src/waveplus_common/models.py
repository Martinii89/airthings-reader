"""Shared data model for Airthings Wave Plus sensor readings.

This module intentionally has no BLE or network dependencies so it can be
imported by both the reader (which produces readings) and the tray (which
only displays them) without dragging in bleak.
"""

from __future__ import annotations

from dataclasses import asdict, dataclass
from typing import Optional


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
