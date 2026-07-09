"""
HTTP client for the Airthings dashboard API.

This replaces the old local-Postgres ``store.py``: the dashboard (TanStack
Start) now owns all database access behind its HTTP API, and the CLI/tray are
plain clients of it. Nothing in this package talks to Postgres directly.

Configuration is read from the environment, typically loaded from a ``.env``
file (see ``load_env``) via python-dotenv:

  - ``WAVEPLUS_API_URL``  base URL of the dashboard, e.g.
                          ``https://airthings.example.com`` (no trailing slash
                          for paths to join cleanly).
  - ``WAVEPLUS_API_KEY``  the value sent as ``X-API-Key`` on every request.

Resiliency for the writer (the systemd timer path): a POST that exhausts its
retries is appended to ``readings.jsonl`` instead of being dropped, and a
later ``replay_jsonl()`` drains that file back through the same idempotent
endpoint (``ON CONFLICT (ts) DO NOTHING`` on the server means duplicate
re-POSTs are a no-op, so replay is safe to run repeatedly).
"""

from __future__ import annotations

import json
import os
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Optional

from dotenv import load_dotenv

from waveplus_reader.reader import SensorReading

API_URL_ENV = "WAVEPLUS_API_URL"
API_KEY_ENV = "WAVEPLUS_API_KEY"
DEFAULT_JSONL = "readings.jsonl"
_TIMEOUT = 10.0
_USER_AGENT = "waveplus-reader/1.0 (+https://github.com/martin/airthings-reader)"


class ApiConfig:
    """API endpoint + key, plus the jsonl buffer path for write fallback."""

    def __init__(self, url: str, key: str, buffer_path: Path) -> None:
        self.url = url.rstrip("/")
        self.key = key
        self.buffer_path = buffer_path

    @classmethod
    def from_env(
        cls,
        url: Optional[str] = None,
        key: Optional[str] = None,
        buffer_path: Optional[Path] = None,
    ) -> "ApiConfig":
        base = (url or os.environ.get(API_URL_ENV) or "").strip()
        apikey = (key or os.environ.get(API_KEY_ENV) or "").strip()
        if not base:
            raise RuntimeError(
                f"no API endpoint: set ${API_URL_ENV} (or pass --api-url) "
                "to the dashboard URL"
            )
        if not apikey:
            raise RuntimeError(
                f"no API key: set ${API_KEY_ENV} (or pass --api-key)"
            )
        return cls(base, apikey, buffer_path or Path(DEFAULT_JSONL))


def load_env(env_file: Optional[str]) -> None:
    """
    Load a ``.env`` file into the environment.

    ``env_file`` may be a path (loaded if it exists), None (python-dotenv's
    default: look for ``.env`` in the CWD and walk up), or "" (skip loading).
    Existing environment variables are *not* overridden, so a real env or a
    systemd ``EnvironmentFile=`` always wins.
    """
    if env_file == "":
        return
    if env_file:
        load_dotenv(env_file, override=False)
    else:
        load_dotenv(override=False)


# --- writes ----------------------------------------------------------------


def _post_request(cfg: ApiConfig, path: str, body_bytes: bytes) -> None:
    """Issue a single POST to ``<cfg.url><path>``; raise on non-2xx."""
    req = urllib.request.Request(
        f"{cfg.url}{path}",
        data=body_bytes,
        method="POST",
        headers={
            "Content-Type": "application/json",
            "X-API-Key": cfg.key,
            "User-Agent": _USER_AGENT,
        },
    )
    with urllib.request.urlopen(req, timeout=_TIMEOUT) as resp:
        status = resp.status
        if status < 200 or status >= 300:
            raise RuntimeError(f"POST {path}: HTTP {status}")
        # Drain the body (the server returns {inserted: bool}).
        resp.read()


def post_reading(
    cfg: ApiConfig,
    reading: SensorReading,
    *,
    retries: int = 3,
    backoff: float = 2.0,
) -> bool:
    """
    POST one reading to ``/api/readings``.

    Retries with exponential backoff. Returns True if successfully delivered
    (inserted or treated as a duplicate no-op by the server). On final failure
    the reading is appended to ``cfg.buffer_path`` (``readings.jsonl``) so a
    later ``replay_jsonl`` can re-send it; returns False in that case.
    """
    payload = json.dumps(reading.to_dict()).encode("utf-8")
    last_err: Optional[Exception] = None
    for attempt in range(1, retries + 1):
        try:
            _post_request(cfg, "/api/readings", payload)
            return True
        except Exception as e:  # noqa: BLE001 - retry on anything; this is the resiliency layer
            last_err = e
            if attempt < retries:
                time.sleep(backoff * attempt)
    print(
        f"POST /api/readings failed after {retries} attempts: {last_err}. "
        f"Buffering to {cfg.buffer_path}.",
        file=sys.stderr,
        flush=True,
    )
    try:
        with cfg.buffer_path.open("a", encoding="utf-8") as f:
            f.write(f"{json.dumps(reading.to_dict())}\n")
    except Exception as e:  # noqa: BLE001 - never crash the timer on a buffer error
        print(f"failed to buffer reading to {cfg.buffer_path}: {e}", file=sys.stderr, flush=True)
    return False


# --- reads -----------------------------------------------------------------


def get_latest(cfg: ApiConfig) -> Optional[dict]:
    """
    GET ``/api/readings/latest`` and return the long-named payload dict, or
    None if the table is empty (HTTP 404). Other errors are raised.
    """
    req = urllib.request.Request(
        f"{cfg.url}/api/readings/latest",
        method="GET",
        headers={"X-API-Key": cfg.key, "User-Agent": _USER_AGENT},
    )
    try:
        with urllib.request.urlopen(req, timeout=_TIMEOUT) as resp:
            data = resp.read()
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return None
        raise
    return json.loads(data)


# --- replay ----------------------------------------------------------------


def replay_jsonl(cfg: ApiConfig, path: Optional[Path] = None) -> tuple[int, int]:
    """
    Drain a ``readings.jsonl`` buffer back to the API.

    Each line is POSTed individually (idempotent); successfully sent lines are
    removed from the file. On partial failure the remaining lines are kept.
    Returns ``(sent, remaining)``. A missing file is a no-op: ``(0, 0)``.
    """
    buf = path or cfg.buffer_path
    if not buf.exists():
        return (0, 0)

    lines = buf.read_text(encoding="utf-8").splitlines()
    if not lines:
        return (0, 0)

    sent = 0
    kept: list[str] = []
    skipped: list[str] = []
    for raw in lines:
        s = raw.strip()
        if not s:
            continue
        # Skip lines that aren't valid JSON (e.g. log messages that leaked
        # into the buffer when stdout was redirected into readings.jsonl).
        try:
            obj = json.loads(s)
        except json.JSONDecodeError:
            print(f"replay: skipping non-JSON line: {s}", file=sys.stderr, flush=True)
            skipped.append(s)
            continue
        # Normalize old "+00:00" offsets to "Z" so the server accepts them.
        ts = obj.get("timestamp")
        if isinstance(ts, str) and ts.endswith("+00:00"):
            obj["timestamp"] = ts[: -len("+00:00")] + "Z"
            s = json.dumps(obj)
        try:
            _post_request(cfg, "/api/readings", s.encode("utf-8"))
            sent += 1
        except Exception as e:  # noqa: BLE101 - keep the line on any failure
            print(f"replay: keeping line ({e}): {s}", file=sys.stderr, flush=True)
            kept.append(s)

    if kept:
        buf.write_text("\n".join(kept) + "\n", encoding="utf-8")
    else:
        buf.unlink()
    return (sent, len(kept))