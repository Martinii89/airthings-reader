"""
Configurable air-quality thresholds.

Each metric maps to an ordered list of ``Band`` thresholds. A value falls into the
first band whose ``upper_bound`` it does not exceed; values above the last band's
bound take the last band's label. Bands must be listed in ascending ``upper_bound``
order (use ``None`` for an open-ended upper bound).

To re-tune the system, edit only ``THRESHOLDS`` below — nothing else hardcodes the
cut points. Each entry is keyed by the ``SensorReading`` field name it classifies.
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Optional

from waveplus_reader.reader import SensorReading


@dataclass(frozen=True)
class Band:
    """An inclusive upper bound for a label. ``None`` means no upper limit."""

    upper_bound: Optional[float]
    label: str


@dataclass
class MetricThresholds:
    """Thresholds for a single metric, plus display hints for the UI."""

    field: str
    bands: tuple[Band, ...]
    unit: str = ""
    digits: int = 0

    def classify(self, value: Optional[float]) -> Optional[str]:
        """Return the band label for ``value``, or ``None`` if it is missing."""
        if value is None:
            return None
        for band in self.bands:
            if band.upper_bound is None or value <= band.upper_bound:
                return band.label
        return self.bands[-1].label


# --- editable configuration ------------------------------------------------
#
# Bands are ascending by upper_bound. The label is free-form but the strings
# below are understood by the status mapping in this module (good/fair/poor/low/high).

THRESHOLDS: dict[str, MetricThresholds] = {
    "radon_short_term_avg_bq_m3": MetricThresholds(
        field="radon_short_term_avg_bq_m3",
        bands=(
            Band(100, "good"),
            Band(200, "fair"),
            Band(None, "poor"),
        ),
        unit="Bq/m3",
    ),
    "radon_long_term_avg_bq_m3": MetricThresholds(
        field="radon_long_term_avg_bq_m3",
        bands=(
            Band(100, "good"),
            Band(200, "fair"),
            Band(None, "poor"),
        ),
        unit="Bq/m3",
    ),
    "temperature_c": MetricThresholds(
        field="temperature_c",
        bands=(
            Band(18, "low"),
            Band(25, "good"),
            Band(None, "high"),
        ),
        unit="C",
        digits=1,
    ),
    "humidity_pct": MetricThresholds(
        field="humidity_pct",
        bands=(
            Band(25, "poor"),
            Band(30, "fair"),
            Band(60, "good"),
            Band(70, "fair"),
            Band(None, "poor"),
        ),
        unit="%",
        digits=1,
    ),
    "co2_ppm": MetricThresholds(
        field="co2_ppm",
        bands=(
            Band(800, "good"),
            Band(1000, "fair"),
            Band(None, "poor"),
        ),
        unit="ppm",
    ),
    "voc_ppb": MetricThresholds(
        field="voc_ppb",
        bands=(
            Band(250, "good"),
            Band(2000, "fair"),
            Band(None, "poor"),
        ),
        unit="ppb",
    ),
}


# Severity ordering for labels -> tray status color. "good" is the only calm
# state; everything else is at least a warning.
_LABEL_SEVERITY = {
    "good": 0,
    "fair": 1,
    "low": 1,
    "high": 1,
    "poor": 2,
}
_LABEL_STATUS = {
    "good": "green",
    "fair": "amber",
    "low": "amber",
    "high": "amber",
    "poor": "red",
}


def label_severity(label: Optional[str]) -> int:
    """Rank a band label so the worst across metrics can be picked."""
    if label is None:
        return -1
    return _LABEL_SEVERITY.get(label, 1)


def label_to_status(label: Optional[str]) -> str:
    """Map a band label to a tray status color (green/amber/red/gray)."""
    if label is None:
        return "gray"
    return _LABEL_STATUS.get(label, "amber")


def classify_reading(reading: SensorReading) -> dict[str, Optional[str]]:
    """Classify every configured metric of a reading into band labels."""
    data = reading.to_dict()
    return {field: th.classify(data.get(field)) for field, th in THRESHOLDS.items()}


def classify_dict(data: dict) -> dict[str, Optional[str]]:
    """Like ``classify_reading`` but takes an already-decoded dict."""
    return {field: th.classify(data.get(field)) for field, th in THRESHOLDS.items()}


def worst_status(data: dict) -> str:
    """Return the worst tray status across all configured metrics."""
    labels = classify_dict(data).values()
    if not any(labels):
        return "gray"
    worst = max(
        (label for label in labels if label is not None),
        key=label_severity,
        default="gray",
    )
    return label_to_status(worst)
