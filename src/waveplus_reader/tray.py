"""
System-tray viewer for Airthings Wave Plus readings.

Polling is still owned by the systemd timer in ``systemd/`` (resilient to
sleep, survives the tray not running), which appends one compact-JSON line
per reading to a jsonl log file. This tray app watches that file and shows
the latest reading in the panel tray:

  - tray icon color reflects the worst of CO2 / radon (green / amber / red)
  - the context menu lists every sensor value and the timestamp
  - "Refresh now" does an on-demand BLE read on a background thread and
    appends the result to the same log file, so the display source of
    truth stays single.

Requires PySide6 (install with: pip install -e ".[tray]").

Note for GNOME (Fedora Workstation default): the shell has no native tray.
Install the "AppIndicator and KStatusNotifierItem Support" extension from
extensions.gnome.org, or run the KDE spin.
"""

from __future__ import annotations

import argparse
import asyncio
import json
import os
import sys
from datetime import datetime
from pathlib import Path
from typing import Optional

from PySide6.QtCore import (
    QFileSystemWatcher,
    QObject,
    Qt,
    QThread,
    QTimer,
    Signal,
)
from PySide6.QtGui import QAction, QColor, QIcon, QPainter, QPixmap
from PySide6.QtWidgets import QApplication, QMenu, QSystemTrayIcon

from waveplus_reader.reader import read_once


DEFAULT_READINGS = Path("readings.jsonl")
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
    """Return the worst of CO2 / radon status, or 'gray' if unknown."""
    co2 = d.get("co2_ppm")
    radon = d.get("radon_short_term_avg_bq_m3")
    levels: list[str] = []
    if co2 is not None:
        levels.append("red" if co2 >= 1000 else "amber" if co2 >= 800 else "green")
    if radon is not None:
        levels.append("red" if radon >= 300 else "amber" if radon >= 100 else "green")
    if not levels:
        return "gray"
    return max(levels, key=lambda lvl: _STATUS_RANK[lvl])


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


def read_last_line(path: Path) -> Optional[str]:
    """Return the last non-empty line of ``path``, or None if empty/missing."""
    if not path.exists():
        return None
    size = path.stat().st_size
    if size == 0:
        return None
    with path.open("rb") as f:
        # a reading is ~250 bytes; read up to 4 KiB from the end to be safe
        f.seek(max(0, size - 4096), os.SEEK_SET)
        data = f.read()
    text = data.decode("utf-8", errors="replace").rstrip("\n")
    if not text:
        return None
    if "\n" in text:
        return text.rsplit("\n", 1)[1]
    return text


def _fmt(v, suffix: str, digits: int = 0) -> str:
    if v is None:
        return "n/a"
    return f"{v:.{digits}f} {suffix}" if digits else f"{int(v)} {suffix}"


def _fmt_time(ts: Optional[str]) -> str:
    if not ts:
        return "n/a"
    try:
        return datetime.fromisoformat(ts).astimezone().strftime("%Y-%m-%d %H:%M")
    except ValueError:
        return ts


class RefreshWorker(QObject):
    """Runs a single BLE read on a background thread."""

    finished_ok = Signal(dict)
    failed = Signal(str)

    def __init__(self, mac: str, retries: int, readings_path: Path) -> None:
        super().__init__()
        self._mac = mac
        self._retries = retries
        self._readings_path = readings_path

    def run(self) -> None:
        try:
            reading = asyncio.run(read_once(self._mac, retries=self._retries))
        except Exception as e:  # noqa: BLE001 — surface any failure to the tray
            self.failed.emit(str(e))
            return
        data = reading.to_dict()
        try:
            with self._readings_path.open("a") as f:
                f.write(json.dumps(data) + "\n")
        except OSError as e:
            # reading succeeded but we couldn't log it; still update the tray
            self.failed.emit(f"read ok, but failed to append to {self._readings_path}: {e}")
            self.finished_ok.emit(data)
            return
        self.finished_ok.emit(data)


class TrayApp(QObject):
    def __init__(self, mac: Optional[str], readings_path: Path, retries: int) -> None:
        super().__init__()
        self._mac = mac
        self._readings_path = readings_path
        self._retries = retries
        self._last_status = "gray"
        self._refresh_thread: Optional[QThread] = None
        self._refresh_worker: Optional[RefreshWorker] = None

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
        self._refresh_action = menu.addAction("Refresh now")
        self._refresh_action.triggered.connect(self._on_refresh_now)
        menu.addSeparator()
        quit_action = menu.addAction("Quit")
        quit_action.triggered.connect(QApplication.quit)

        self._tray.setContextMenu(menu)

        self._watcher = QFileSystemWatcher()
        self._watcher.fileChanged.connect(self._refresh_from_file)
        self._add_watch_if_present()

        self._poll = QTimer(self)
        self._poll.timeout.connect(self._refresh_from_file)
        self._poll.start(POLL_INTERVAL_MS)

        if not QSystemTrayIcon.isSystemTrayAvailable():
            print(
                "Warning: no system tray detected. On GNOME, install the "
                "'AppIndicator and KStatusNotifierItem Support' extension.",
                file=sys.stderr,
            )

        self._refresh_from_file()

    def show(self) -> None:
        self._tray.show()

    # --- file watching -------------------------------------------------

    def _add_watch_if_present(self) -> None:
        if self._readings_path.exists():
            try:
                self._watcher.addPath(str(self._readings_path))
            except Exception:
                pass  # the 30s poll is the backstop

    def _refresh_from_file(self) -> None:
        # inotify can drop the watch after some editors rewrite the file
        self._add_watch_if_present()
        line = read_last_line(self._readings_path)
        if not line:
            return
        try:
            data = json.loads(line)
        except json.JSONDecodeError:
            return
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

        values = (
            _fmt(temp, "C", 1),
            _fmt(hum, "%", 1),
            _fmt(co2, "ppm"),
            _fmt(voc, "ppb"),
            f"{radon_st} Bq/m3" if radon_st is not None else "n/a",
            f"{radon_lt} Bq/m3" if radon_lt is not None else "n/a",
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

    # --- on-demand refresh --------------------------------------------

    def _on_refresh_now(self) -> None:
        if not self._mac:
            self._tray.showMessage(
                "Airthings Wave Plus",
                "No MAC configured (pass --mac or set WAVEPLUS_MAC).",
                QSystemTrayIcon.MessageIcon.Warning,
            )
            return
        if self._refresh_thread is not None and self._refresh_thread.isRunning():
            return  # already refreshing

        self._refresh_action.setEnabled(False)
        self._refresh_action.setText("Refreshing...")

        thread = QThread()
        worker = RefreshWorker(self._mac, self._retries, self._readings_path)
        worker.moveToThread(thread)
        thread.started.connect(worker.run)
        worker.finished_ok.connect(self._on_refresh_ok)
        worker.failed.connect(self._on_refresh_failed)
        worker.finished_ok.connect(thread.quit)
        worker.failed.connect(thread.quit)
        thread.finished.connect(worker.deleteLater)
        thread.finished.connect(thread.deleteLater)
        thread.finished.connect(self._on_refresh_thread_finished)
        self._refresh_thread = thread
        self._refresh_worker = worker
        thread.start()

    def _on_refresh_thread_finished(self) -> None:
        self._refresh_action.setEnabled(True)
        self._refresh_action.setText("Refresh now")
        self._refresh_thread = None
        self._refresh_worker = None

    def _on_refresh_ok(self, data: dict) -> None:
        # immediate update; the file watcher will confirm shortly
        self._apply_reading(data)

    def _on_refresh_failed(self, msg: str) -> None:
        self._tray.showMessage(
            "Airthings Wave Plus",
            f"Refresh failed: {msg}",
            QSystemTrayIcon.MessageIcon.Critical,
        )


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="waveplus-tray",
        description="System-tray viewer for Airthings Wave Plus readings.",
    )
    p.add_argument(
        "--mac",
        default=os.environ.get("WAVEPLUS_MAC"),
        help="Device MAC (for 'Refresh now'). Default: $WAVEPLUS_MAC.",
    )
    p.add_argument(
        "--readings",
        type=Path,
        default=DEFAULT_READINGS,
        help=f"Path to readings.jsonl (default: {DEFAULT_READINGS}).",
    )
    p.add_argument(
        "--retries",
        type=int,
        default=3,
        help="BLE connect retries for 'Refresh now' (default: 3).",
    )
    return p


def main() -> None:
    args = build_parser().parse_args()
    app = QApplication(sys.argv)
    app.setQuitOnLastWindowClosed(False)
    tray = TrayApp(args.mac, args.readings, args.retries)
    tray.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
