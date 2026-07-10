"""
System-tray viewer for Airthings Wave Plus readings.

The dashboard API (TanStack Start) is the single owner of the database; this
tray is a pure viewer that polls ``GET /api/readings/latest`` on a 30s QTimer:

  - tray icon color reflects the worst of CO2 / radon (green / amber / red)
  - the context menu lists every sensor value and the timestamp

The tray never talks to the device itself — data collection is owned by the
reader (a systemd timer runs it) — so the display survives the tray not
running. Connect via $WAVEPLUS_API_URL + $WAVEPLUS_API_KEY (loaded from a .env
file, see --env-file). Without them the tray refuses to start.

Requires PySide6.

Note for GNOME (Fedora Workstation default): the shell has no native tray.
Install the "AppIndicator and KStatusNotifierItem Support" extension from
extensions.gnome.org, or run the KDE spin.
"""

from __future__ import annotations

import argparse
import sys
from datetime import datetime
from typing import Optional

from PySide6.QtCore import (
    QObject,
    Qt,
    QTimer,
)
from PySide6.QtGui import QAction, QColor, QIcon, QPainter, QPixmap
from PySide6.QtWidgets import QApplication, QMenu, QSystemTrayIcon

from waveplus_common import api
from waveplus_common.thresholds import THRESHOLDS, worst_status


POLL_INTERVAL_MS = 30_000

_STATUS_RANK = {"green": 0, "amber": 1, "red": 2}
_STATUS_COLOR = {
    "green": "#2e7d32",
    "amber": "#ef6c00",
    "red": "#c62828",
    "gray": "#9e9e9e",
}

# Label prefixes used in the context menu; order must match the values list
# assembled in TrayApp._apply_reading.
_METRIC_LABELS = (
    "Temperature",
    "Humidity",
    "CO2",
    "VOC",
    "Radon (1h)",
    "Radon (long)",
    "Pressure",
    "Updated",
)


def classify_reading(d: dict) -> str:
    """Return the worst tray status across all configured metrics, or 'gray'."""
    return worst_status(d)


def make_icon(status: str, size: int = 64) -> QIcon:
    pixmap = QPixmap(size, size)
    pixmap.fill(Qt.GlobalColor.transparent)
    p = QPainter(pixmap)
    p.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    p.setPen(Qt.PenStyle.NoPen)
    p.setBrush(QColor(_STATUS_COLOR[status]))
    p.drawEllipse(6, 6, size - 12, size - 12)
    p.end()
    return QIcon(pixmap)


def _fmt(v, suffix: str, digits: int = 0) -> str:
    if v is None:
        return "n/a"
    return f"{v:.{digits}f} {suffix}" if digits else f"{int(v)} {suffix}"


def _fmt_time(ts: Optional[str]) -> str:
    if not ts:
        return "n/a"
    try:
        # The API returns a UTC 'YYYY-MM-DDTHH:MM:SSZ' string; fromisoformat
        # handles it (Py3.11+ accepts the trailing 'Z'). Fall back to the raw
        # string on any parse error so the tray still shows something.
        return datetime.fromisoformat(ts).astimezone().strftime("%Y-%m-%d %H:%M")
    except ValueError:
        return ts


class TrayApp(QObject):
    def __init__(self, cfg: api.ApiConfig) -> None:
        super().__init__()
        self._cfg = cfg
        self._last_status = "gray"

        self._tray = QSystemTrayIcon()
        self._tray.setIcon(make_icon("gray"))
        self._tray.setToolTip("Airthings Wave Plus - waiting for first reading")

        menu = QMenu()
        self._header_action = menu.addAction("No readings yet")
        self._header_action.setEnabled(False)
        menu.addSeparator()

        self._metric_actions: list[QAction] = []
        for label in _METRIC_LABELS:
            act = menu.addAction(f"{label}: -")
            act.setEnabled(False)
            self._metric_actions.append(act)

        menu.addSeparator()
        quit_action = menu.addAction("Quit")
        quit_action.triggered.connect(QApplication.quit)

        self._tray.setContextMenu(menu)

        self._poll = QTimer(self)
        self._poll.timeout.connect(self._refresh_from_api)
        self._poll.start(POLL_INTERVAL_MS)

        if not QSystemTrayIcon.isSystemTrayAvailable():
            print(
                "Warning: no system tray detected. On GNOME, install the "
                "'AppIndicator and KStatusNotifierItem Support' extension.",
                file=sys.stderr,
            )

        self._refresh_from_api()

    def show(self) -> None:
        self._tray.show()

    # --- API polling ---------------------------------------------------

    def _refresh_from_api(self) -> None:
        try:
            data = api.get_latest(self._cfg)
        except Exception as e:  # noqa: BLE001 — never crash the tray on an API hiccup
            print(f"API poll failed: {e}", file=sys.stderr)
            return
        if data is not None:
            self._apply_reading(data)

    # --- display -------------------------------------------------------

    def _apply_reading(self, d: dict) -> None:
        status = classify_reading(d)
        self._tray.setIcon(make_icon(status))

        temp = d.get("temperature_c")
        hum = d.get("humidity_pct")
        co2 = d.get("co2_ppm")
        voc = d.get("voc_ppb")
        radon_st = d.get("radon_short_term_avg_bq_m3")
        radon_lt = d.get("radon_long_term_avg_bq_m3")
        pressure = d.get("pressure_hpa")
        ts = d.get("timestamp")

        classification = {
            "temperature_c": THRESHOLDS["temperature_c"].classify(temp),
            "humidity_pct": THRESHOLDS["humidity_pct"].classify(hum),
            "co2_ppm": THRESHOLDS["co2_ppm"].classify(co2),
            "voc_ppb": THRESHOLDS["voc_ppb"].classify(voc),
            "radon_short_term_avg_bq_m3": THRESHOLDS["radon_short_term_avg_bq_m3"].classify(radon_st),
            "radon_long_term_avg_bq_m3": THRESHOLDS["radon_long_term_avg_bq_m3"].classify(radon_lt),
        }

        def _with_label(field: str, value: str) -> str:
            label = classification.get(field)
            return f"{value} ({label})" if label else value

        values = (
            _with_label("temperature_c", _fmt(temp, "C", 1)),
            _with_label("humidity_pct", _fmt(hum, "%", 1)),
            _with_label("co2_ppm", _fmt(co2, "ppm")),
            _with_label("voc_ppb", _fmt(voc, "ppb")),
            _with_label("radon_short_term_avg_bq_m3",
                        f"{radon_st} Bq/m3" if radon_st is not None else "n/a"),
            _with_label("radon_long_term_avg_bq_m3",
                        f"{radon_lt} Bq/m3" if radon_lt is not None else "n/a"),
            _fmt(pressure, "hPa", 1),
            _fmt_time(ts),
        )
        for action, value in zip(self._metric_actions, values):
            action.setText(f"{action.text().split(':', 1)[0]}: {value}")

        summary = f"CO2 {_fmt(co2, 'ppm')} - {_fmt(temp, 'C', 1)} - {_fmt(hum, '%', 1)}"
        self._tray.setToolTip(
            f"Airthings Wave Plus\n{summary}\nupdated {_fmt_time(ts)}"
        )
        self._header_action.setText(summary)

        # notify on transition to a worse status (skip the initial unknown state,
        # which may be a stale reading from the log file)
        if (
            self._last_status != "gray"
            and _STATUS_RANK[status] > _STATUS_RANK[self._last_status]
            and status in ("amber", "red")
        ):
            self._tray.showMessage(
                "Airthings Wave Plus",
                f"Air quality dropped to {status}: {summary}",
                QSystemTrayIcon.MessageIcon.Warning,
            )
        self._last_status = status


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="waveplus-tray",
        description="System-tray viewer for Airthings Wave Plus readings "
        "(polls the dashboard API).",
    )
    p.add_argument(
        "--env-file",
        default=None,
        help=(
            "Path to a .env file holding WAVEPLUS_API_URL and WAVEPLUS_API_KEY. "
            "Default: python-dotenv looks for .env from the CWD upward. Pass "
            "'' to skip file loading and use the real environment only."
        ),
    )
    p.add_argument(
        "--api-url",
        default=None,
        help="Override $WAVEPLUS_API_URL (default: env / .env).",
    )
    p.add_argument(
        "--api-key",
        default=None,
        help="Override $WAVEPLUS_API_KEY (default: env / .env).",
    )
    return p


def main() -> None:
    args = build_parser().parse_args()
    api.load_env(args.env_file)
    try:
        cfg = api.ApiConfig.from_env(url=args.api_url, key=args.api_key)
    except RuntimeError as e:
        print(
            f"Error: {e}. The tray reads its data from the dashboard API; set "
            "WAVEPLUS_API_URL and WAVEPLUS_API_KEY (in a .env file via "
            "--env-file, or in the real environment).",
            file=sys.stderr,
        )
        sys.exit(2)

    app = QApplication(sys.argv)
    app.setQuitOnLastWindowClosed(False)
    tray = TrayApp(cfg)
    tray.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()