"""Evidence normalization and durable JSONL storage."""

from __future__ import annotations

import csv
import json
import math
import re
import threading
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Mapping


_SAFE_SESSION_ID = re.compile(r"^[A-Za-z0-9_-]{1,80}$")


def utc_now() -> str:
    return datetime.now(timezone.utc).replace(microsecond=0).isoformat().replace("+00:00", "Z")


@dataclass(frozen=True)
class EvidenceRecord:
    """A normalized observation; decoded and spectrum evidence stay distinct."""

    session_id: str
    observed_at: str
    source: str
    kind: str
    data: Mapping[str, Any]
    frequency_hz: int | None = None

    def to_dict(self) -> dict[str, Any]:
        result: dict[str, Any] = {
            "session_id": self.session_id,
            "observed_at": self.observed_at,
            "source": self.source,
            "kind": self.kind,
            "data": dict(self.data),
        }
        if self.frequency_hz is not None:
            result["frequency_hz"] = self.frequency_hz
        return result

    @classmethod
    def from_dict(cls, value: Mapping[str, Any]) -> "EvidenceRecord":
        return cls(
            session_id=str(value["session_id"]),
            observed_at=str(value["observed_at"]),
            source=str(value["source"]),
            kind=str(value["kind"]),
            data=dict(value.get("data", {})),
            frequency_hz=(
                int(value["frequency_hz"])
                if value.get("frequency_hz") is not None
                else None
            ),
        )


def _safe_session_id(session_id: str) -> str:
    if not isinstance(session_id, str) or not _SAFE_SESSION_ID.fullmatch(session_id):
        raise ValueError("invalid session_id")
    return session_id


def _as_frequency_hz(value: Any) -> int | None:
    if value is None:
        return None
    if isinstance(value, bool):
        return None
    if isinstance(value, (int, float)):
        numeric = float(value)
        if not math.isfinite(numeric) or numeric <= 0:
            return None
        if numeric < 1000000:
            numeric *= 1000000
        return int(round(numeric))
    text = str(value).strip().lower()
    match = re.fullmatch(r"([0-9]+(?:\.[0-9]+)?)\s*(mhz|khz|hz)?", text)
    if not match:
        return None
    numeric = float(match.group(1))
    multiplier = {"mhz": 1000000, "khz": 1000, "hz": 1, None: 1}[match.group(2)]
    return int(round(numeric * multiplier))


def parse_rtl_433_line(line: str, session_id: str) -> EvidenceRecord | None:
    """Parse one rtl_433 JSON output line without guessing unknown protocols."""

    try:
        payload = json.loads(line)
    except (TypeError, json.JSONDecodeError):
        return None
    if not isinstance(payload, dict):
        return None

    frequency = None
    for key in ("frequency_hz", "frequency", "freq"):
        frequency = _as_frequency_hz(payload.get(key))
        if frequency is not None:
            break
    observed_at = payload.get("time")
    if not isinstance(observed_at, str) or not observed_at.strip():
        observed_at = utc_now()
    return EvidenceRecord(
        session_id=_safe_session_id(session_id),
        observed_at=observed_at,
        source="rtl_433",
        kind="decoded",
        data=payload,
        frequency_hz=frequency,
    )


def _power_timestamp(date_value: str, time_value: str) -> str:
    date_value = date_value.strip()
    time_value = time_value.strip()
    if date_value and time_value:
        return f"{date_value}T{time_value}Z"
    return utc_now()


def parse_rtl_power_line(line: str, session_id: str) -> EvidenceRecord | None:
    """Parse rtl_power CSV into spectrum evidence, never a decoded device event."""

    if not isinstance(line, str) or not line.strip() or line.lstrip().startswith("#"):
        return None
    try:
        fields = next(csv.reader([line]))
    except (csv.Error, StopIteration):
        return None
    if len(fields) < 7:
        return None
    try:
        low_hz = float(fields[2].strip())
        high_hz = float(fields[3].strip())
        bin_width_hz = float(fields[4].strip())
        samples = float(fields[5].strip())
        power_db = float(fields[6].strip())
    except (TypeError, ValueError):
        return None
    values = (low_hz, high_hz, bin_width_hz, samples, power_db)
    if not all(math.isfinite(value) for value in values):
        return None
    return EvidenceRecord(
        session_id=_safe_session_id(session_id),
        observed_at=_power_timestamp(fields[0], fields[1]),
        source="rtl_power",
        kind="spectrum_sample",
        frequency_hz=int(round((low_hz + high_hz) / 2.0)),
        data={
            "frequency_low_hz": int(round(low_hz)),
            "frequency_high_hz": int(round(high_hz)),
            "bin_width_hz": int(round(bin_width_hz)),
            "samples": samples,
            "power_db": power_db,
        },
    )


class EvidenceStore:
    """Append-only per-session JSONL evidence files."""

    def __init__(self, root: str | Path):
        self.root = Path(root)
        self.evidence_dir = self.root / "evidence"
        self.capture_dir = self.root / "captures"
        self.session_dir = self.root / "sessions"
        self.evidence_dir.mkdir(parents=True, exist_ok=True)
        self.capture_dir.mkdir(parents=True, exist_ok=True)
        self.session_dir.mkdir(parents=True, exist_ok=True)
        self._lock = threading.RLock()

    def path_for(self, session_id: str) -> Path:
        return self.evidence_dir / f"{_safe_session_id(session_id)}.jsonl"

    def append(self, record: EvidenceRecord) -> None:
        path = self.path_for(record.session_id)
        encoded = json.dumps(record.to_dict(), sort_keys=True, separators=(",", ":"), allow_nan=False)
        with self._lock:
            with path.open("a", encoding="utf-8") as stream:
                stream.write(encoded)
                stream.write("\n")
                stream.flush()

    def read(self, session_id: str) -> list[EvidenceRecord]:
        path = self.path_for(session_id)
        if not path.exists():
            return []
        records: list[EvidenceRecord] = []
        with self._lock:
            with path.open("r", encoding="utf-8") as stream:
                for line in stream:
                    try:
                        value = json.loads(line)
                        if isinstance(value, dict):
                            records.append(EvidenceRecord.from_dict(value))
                    except (json.JSONDecodeError, KeyError, TypeError, ValueError):
                        continue
        return records

    def capture_path(self, session_id: str) -> Path:
        """Return the service-owned raw-I/Q artifact path for a session."""

        return self.capture_dir / f"{_safe_session_id(session_id)}.cu8"

    def evidence_path(self, session_id: str) -> Path:
        """Return the service-owned JSONL evidence path for a session."""

        return self.path_for(session_id)

    def session_path(self, session_id: str) -> Path:
        """Return the service-owned durable metadata path for a session."""

        return self.session_dir / f"{_safe_session_id(session_id)}.json"

    def save_session(self, value: Mapping[str, Any]) -> None:
        """Atomically persist the small public session manifest."""

        session_id = _safe_session_id(str(value["session_id"]))
        path = self.session_path(session_id)
        temporary = path.with_suffix(".tmp")
        encoded = json.dumps(dict(value), sort_keys=True, separators=(",", ":"), allow_nan=False)
        with self._lock:
            temporary.write_text(encoded, encoding="utf-8")
            temporary.replace(path)

    def read_sessions(self) -> list[dict[str, Any]]:
        """Read durable public session manifests, ignoring corrupt entries."""

        values: list[dict[str, Any]] = []
        with self._lock:
            for path in sorted(self.session_dir.glob("*.json")):
                try:
                    value = json.loads(path.read_text(encoding="utf-8"))
                    if isinstance(value, dict) and isinstance(value.get("session_id"), str):
                        values.append(value)
                except (OSError, UnicodeDecodeError, json.JSONDecodeError, TypeError, ValueError):
                    continue
        return values
