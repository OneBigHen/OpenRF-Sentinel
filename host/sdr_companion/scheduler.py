"""Bounded recurring passive discovery for the independent Explorer SDR."""

from __future__ import annotations

from collections import deque
from datetime import datetime, timezone
import math
import threading
from typing import Any, Callable, Iterable, Mapping


def _now() -> str:
    return datetime.now(timezone.utc).replace(microsecond=0).isoformat().replace("+00:00", "Z")


class DiscoveryScheduler:
    """Run one bounded scan per interval; never calls Sentinel APIs."""

    _MAX_TARGETED_REVISITS = 3
    _SIGNAL_MARGIN_DB = 6.0

    def __init__(
        self,
        start_scan: Callable[[dict[str, Any]], Any],
        catalog_health: Callable[[], Mapping[str, Any]],
        frequencies_hz: tuple[int, ...],
        duration_seconds: int = 10,
        interval_seconds: float = 300,
    ):
        if not frequencies_hz:
            raise ValueError("discovery requires at least one frequency")
        if duration_seconds < 1 or duration_seconds > 60:
            raise ValueError("discovery duration must be between 1 and 60 seconds")
        if interval_seconds <= 0 or interval_seconds > 86400:
            raise ValueError("discovery interval must be positive and bounded")
        self._start_scan = start_scan
        self._catalog_health = catalog_health
        self._frequencies_hz = tuple(frequencies_hz)
        self._duration_seconds = duration_seconds
        self._interval_seconds = interval_seconds
        self._lock = threading.RLock()
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None
        self._enabled = False
        self._runs = 0
        self._skipped = 0
        self._last_started_at: str | None = None
        self._last_session_id: str | None = None
        self._last_error: str | None = None
        self._pending_targeted: deque[int] = deque()
        self._pending_targeted_set: set[int] = set()
        self._baselines: dict[tuple[int, int], dict[str, float]] = {}
        self._activity_counts: dict[tuple[int, int], int] = {}
        self._coarse_sweeps = 0
        self._targeted_revisits = 0
        self._last_mode = "coarse_sweep"

    def record_observations(self, records: Iterable[Any]) -> None:
        """Learn bounded noise baselines and queue only useful revisits."""

        with self._lock:
            for record in records:
                frequency = getattr(record, "frequency_hz", None)
                data = getattr(record, "data", {})
                kind = getattr(record, "kind", "")
                observed_at = getattr(record, "observed_at", "")
                if isinstance(record, Mapping):
                    frequency = record.get("frequency_hz")
                    data = record.get("data", {})
                    kind = record.get("kind", "")
                    observed_at = record.get("observed_at", "")
                band = self._configured_band(frequency)
                if band is None or not isinstance(data, Mapping):
                    continue
                hour = self._hour(observed_at)
                key = (band, hour)
                baseline = self._baselines.setdefault(key, {"count": 0.0, "mean": 0.0, "max": -math.inf})
                power = self._power(data)
                repeated = self._activity_counts.get(key, 0) >= 1
                above_baseline = (
                    power is not None
                    and baseline["count"] > 0
                    and power > baseline["mean"] + self._SIGNAL_MARGIN_DB
                )
                unknown = kind != "decoded" or not any(
                    data.get(field) for field in ("id", "device_id", "serial")
                )
                if unknown and (repeated or above_baseline):
                    self._queue_targeted(band)
                self._activity_counts[key] = self._activity_counts.get(key, 0) + 1
                if power is not None:
                    count = baseline["count"] + 1.0
                    baseline["mean"] += (power - baseline["mean"]) / count
                    baseline["max"] = max(baseline["max"], power)
                    baseline["count"] = count

    def _configured_band(self, frequency: Any) -> int | None:
        if isinstance(frequency, bool) or not isinstance(frequency, (int, float)):
            return None
        if not math.isfinite(float(frequency)) or frequency <= 0:
            return None
        candidate = min(self._frequencies_hz, key=lambda value: abs(value - int(frequency)))
        return candidate if abs(candidate - int(frequency)) <= 1_000_000 else None

    @staticmethod
    def _power(data: Mapping[str, Any]) -> float | None:
        for field in ("power_db", "rssi_dbm", "rssi", "snr"):
            value = data.get(field)
            if isinstance(value, bool) or not isinstance(value, (int, float)):
                continue
            if math.isfinite(float(value)):
                return float(value)
        return None

    @staticmethod
    def _hour(value: Any) -> int:
        try:
            return datetime.fromisoformat(str(value).replace("Z", "+00:00")).hour
        except (TypeError, ValueError):
            return datetime.now(timezone.utc).hour

    def _queue_targeted(self, frequency: int) -> None:
        if frequency in self._pending_targeted_set:
            return
        if len(self._pending_targeted) >= self._MAX_TARGETED_REVISITS:
            return
        self._pending_targeted.append(frequency)
        self._pending_targeted_set.add(frequency)

    def start(self) -> None:
        with self._lock:
            if self._thread is not None and self._thread.is_alive():
                self._enabled = True
                return
            self._enabled = True
            self._stop.clear()
            self._thread = threading.Thread(
                target=self._run, name="openrf-discovery-scheduler", daemon=True
            )
            self._thread.start()

    def stop(self) -> None:
        with self._lock:
            self._enabled = False
            self._stop.set()
            thread = self._thread
        if thread is not None and thread is not threading.current_thread():
            thread.join(timeout=2.0)

    def configure(
        self,
        enabled: bool,
        interval_seconds: float | None = None,
        duration_seconds: int | None = None,
        frequencies_hz: tuple[int, ...] | None = None,
    ) -> None:
        if interval_seconds is not None and (interval_seconds <= 0 or interval_seconds > 86400):
            raise ValueError("discovery interval must be positive and bounded")
        if duration_seconds is not None and not 1 <= duration_seconds <= 60:
            raise ValueError("discovery duration must be between 1 and 60 seconds")
        if frequencies_hz is not None and not frequencies_hz:
            raise ValueError("discovery requires at least one frequency")
        was_enabled = self.enabled
        if was_enabled:
            self.stop()
        with self._lock:
            if interval_seconds is not None:
                self._interval_seconds = interval_seconds
            if duration_seconds is not None:
                self._duration_seconds = duration_seconds
            if frequencies_hz is not None:
                self._frequencies_hz = tuple(frequencies_hz)
        if enabled:
            self.start()

    @property
    def enabled(self) -> bool:
        with self._lock:
            return self._enabled

    def run_once(self) -> Any | None:
        with self._lock:
            if not self._enabled:
                return None
            if self._pending_targeted:
                frequency = self._pending_targeted.popleft()
                self._pending_targeted_set.discard(frequency)
                frequencies = (frequency,)
                duration = min(60, max(self._duration_seconds, self._duration_seconds * 2))
                mode = "targeted_revisit"
                self._targeted_revisits += 1
            else:
                frequencies = self._frequencies_hz
                duration = self._duration_seconds
                mode = "coarse_sweep"
                self._coarse_sweeps += 1
            self._runs += 1
            self._last_started_at = _now()
            self._last_mode = mode
        try:
            if self._catalog_health().get("high_watermark"):
                with self._lock:
                    self._skipped += 1
                    self._last_error = "catalog_high_watermark"
                return None
            session = self._start_scan(
                {
                    "duration_seconds": duration,
                    "frequencies_hz": list(frequencies),
                    "scan_mode": mode,
                }
            )
            with self._lock:
                self._last_session_id = getattr(session, "session_id", None)
                self._last_error = None
            return session
        except Exception as exc:
            # Active-session and missing-backend errors are visible in status;
            # the scheduler thread itself must remain recoverable.
            with self._lock:
                if mode == "targeted_revisit":
                    self._pending_targeted.appendleft(frequencies[0])
                    self._pending_targeted_set.add(frequencies[0])
                self._skipped += 1
                self._last_error = type(exc).__name__
            return None

    def status(self) -> dict[str, Any]:
        with self._lock:
            return {
                "enabled": self._enabled,
                "running": self._thread is not None and self._thread.is_alive(),
                "interval_seconds": self._interval_seconds,
                "duration_seconds": self._duration_seconds,
                "frequencies_hz": list(self._frequencies_hz),
                "runs": self._runs,
                "skipped": self._skipped,
                "last_started_at": self._last_started_at,
                "last_session_id": self._last_session_id,
                "last_error": self._last_error,
                "last_mode": self._last_mode,
                "coarse_sweeps": self._coarse_sweeps,
                "targeted_revisits": self._targeted_revisits,
                "pending_targeted_frequencies": list(self._pending_targeted),
                "baseline_windows": {
                    f"{band}:{hour}": {
                        "samples": int(values["count"]),
                        "mean_power_db": round(values["mean"], 2),
                        "max_power_db": round(values["max"], 2)
                        if values["count"]
                        else None,
                    }
                    for (band, hour), values in self._baselines.items()
                },
                "receive_only": True,
                "sentinel_calls": 0,
            }

    def _run(self) -> None:
        while not self._stop.is_set():
            self.run_once()
            if self._stop.wait(self._interval_seconds):
                return
