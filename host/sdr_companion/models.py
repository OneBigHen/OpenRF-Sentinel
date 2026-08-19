"""Small, JSON-friendly domain models for the host SDR companion."""

from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime, timezone
from enum import Enum
from typing import Any, Mapping


CURATED_FREQUENCIES_HZ = (315000000, 345000000, 433920000, 868300000, 915000000)
MIN_DURATION_SECONDS = 1
MAX_DURATION_SECONDS = 60
DEFAULT_DURATION_SECONDS = 10
MIN_CAPTURE_DURATION_SECONDS = 1
MAX_CAPTURE_DURATION_SECONDS = 30
DEFAULT_CAPTURE_DURATION_SECONDS = 5
CAPTURE_SAMPLE_RATES_HZ = (1024000, 2048000, 2400000)
DEFAULT_CAPTURE_SAMPLE_RATE_HZ = 1024000
MAX_CAPTURE_BYTES = 64 * 1024 * 1024


class ValidationError(ValueError):
    """Raised when an API request is outside the safe scan contract."""


class ScanState(str, Enum):
    IDLE = "idle"
    RUNNING = "running"
    COMPLETED = "completed"
    CANCELLED = "cancelled"
    FAILED = "failed"


@dataclass(frozen=True)
class ScanRequest:
    """A bounded scan request containing no executable or shell parameters."""

    duration_seconds: int = DEFAULT_DURATION_SECONDS
    frequencies_hz: tuple[int, ...] = CURATED_FREQUENCIES_HZ

    @classmethod
    def from_payload(cls, payload: Mapping[str, Any] | None) -> "ScanRequest":
        if payload is None:
            payload = {}
        if not isinstance(payload, Mapping):
            raise ValidationError("request body must be a JSON object")

        duration = payload.get("duration_seconds", DEFAULT_DURATION_SECONDS)
        if isinstance(duration, bool) or not isinstance(duration, int):
            raise ValidationError("duration_seconds must be an integer")
        if not MIN_DURATION_SECONDS <= duration <= MAX_DURATION_SECONDS:
            raise ValidationError(
                f"duration_seconds must be between {MIN_DURATION_SECONDS} and "
                f"{MAX_DURATION_SECONDS}"
            )

        frequencies = payload.get("frequencies_hz", CURATED_FREQUENCIES_HZ)
        if not isinstance(frequencies, (list, tuple)):
            raise ValidationError("frequencies_hz must be a list of curated frequencies")
        if not 1 <= len(frequencies) <= len(CURATED_FREQUENCIES_HZ):
            raise ValidationError(
                f"frequencies_hz must contain between 1 and {len(CURATED_FREQUENCIES_HZ)} frequencies"
            )

        normalized: list[int] = []
        for frequency in frequencies:
            if isinstance(frequency, bool) or not isinstance(frequency, int):
                raise ValidationError("frequencies_hz values must be integers in Hz")
            if frequency not in CURATED_FREQUENCIES_HZ:
                raise ValidationError(f"frequency {frequency} Hz is not a curated frequency")
            if frequency in normalized:
                raise ValidationError("frequencies_hz must not contain duplicates")
            normalized.append(frequency)

        return cls(duration_seconds=duration, frequencies_hz=tuple(normalized))


def utc_timestamp() -> str:
    return datetime.now(timezone.utc).replace(microsecond=0).isoformat().replace("+00:00", "Z")


@dataclass
class ScanSession:
    """Mutable session view exposed by the service and HTTP API."""

    session_id: str
    request: ScanRequest
    state: ScanState = ScanState.IDLE
    created_at: str = ""
    started_at: str | None = None
    finished_at: str | None = None
    backend: str | None = None
    error: str | None = None
    evidence_count: int = 0

    def __post_init__(self) -> None:
        if not self.created_at:
            self.created_at = utc_timestamp()

    def mark_running(self) -> None:
        if self.state is not ScanState.IDLE:
            raise ValueError("only an idle session can start")
        self.state = ScanState.RUNNING
        self.started_at = utc_timestamp()

    def finish(self, state: ScanState, error: str | None = None) -> None:
        if self.state is not ScanState.RUNNING:
            raise ValueError("only a running session can finish")
        if state not in {ScanState.COMPLETED, ScanState.CANCELLED, ScanState.FAILED}:
            raise ValueError("session must finish in a terminal state")
        self.state = state
        self.error = error
        self.finished_at = utc_timestamp()

    def to_dict(self) -> dict[str, object]:
        value: dict[str, object] = {
            "session_id": self.session_id,
            "state": self.state.value,
            "duration_seconds": self.request.duration_seconds,
            "frequencies_hz": list(self.request.frequencies_hz),
            "created_at": self.created_at,
            "started_at": self.started_at,
            "finished_at": self.finished_at,
            "backend": self.backend,
            "evidence_count": self.evidence_count,
        }
        if self.error is not None:
            value["error"] = self.error
        return value


@dataclass(frozen=True)
class CaptureRequest:
    """Bounded raw RTL-SDR I/Q capture request."""

    duration_seconds: int = DEFAULT_CAPTURE_DURATION_SECONDS
    frequency_hz: int = 433920000
    sample_rate_hz: int = DEFAULT_CAPTURE_SAMPLE_RATE_HZ

    @classmethod
    def from_payload(cls, payload: Mapping[str, Any] | None) -> "CaptureRequest":
        if payload is None:
            payload = {}
        if not isinstance(payload, Mapping):
            raise ValidationError("request body must be a JSON object")

        duration = payload.get("duration_seconds", DEFAULT_CAPTURE_DURATION_SECONDS)
        if isinstance(duration, bool) or not isinstance(duration, int):
            raise ValidationError("duration_seconds must be an integer")
        if not MIN_CAPTURE_DURATION_SECONDS <= duration <= MAX_CAPTURE_DURATION_SECONDS:
            raise ValidationError(
                f"duration_seconds must be between {MIN_CAPTURE_DURATION_SECONDS} and "
                f"{MAX_CAPTURE_DURATION_SECONDS} for an I/Q capture"
            )

        frequency = payload.get("frequency_hz", 433920000)
        if isinstance(frequency, bool) or not isinstance(frequency, int):
            raise ValidationError("frequency_hz must be an integer in Hz")
        if frequency not in CURATED_FREQUENCIES_HZ:
            raise ValidationError(f"frequency {frequency} Hz is not a curated frequency")

        sample_rate = payload.get("sample_rate_hz", DEFAULT_CAPTURE_SAMPLE_RATE_HZ)
        if isinstance(sample_rate, bool) or not isinstance(sample_rate, int):
            raise ValidationError("sample_rate_hz must be an integer in Hz")
        if sample_rate not in CAPTURE_SAMPLE_RATES_HZ:
            raise ValidationError(
                "sample_rate_hz must be one of the bounded RTL-SDR sample rates"
            )
        requested_bytes = duration * sample_rate * 2
        if requested_bytes > MAX_CAPTURE_BYTES:
            raise ValidationError(
                "capture would exceed the bounded 64 MiB artifact limit; reduce duration or sample rate"
            )
        return cls(duration, frequency, sample_rate)


@dataclass
class CaptureSession:
    """Mutable raw-I/Q capture session exposed by the local API."""

    session_id: str
    request: CaptureRequest
    state: ScanState = ScanState.IDLE
    created_at: str = ""
    started_at: str | None = None
    finished_at: str | None = None
    backend: str | None = None
    error: str | None = None
    bytes_written: int = 0

    def __post_init__(self) -> None:
        if not self.created_at:
            self.created_at = utc_timestamp()

    def mark_running(self) -> None:
        if self.state is not ScanState.IDLE:
            raise ValueError("only an idle capture can start")
        self.state = ScanState.RUNNING
        self.started_at = utc_timestamp()

    def finish(self, state: ScanState, error: str | None = None) -> None:
        if self.state is not ScanState.RUNNING:
            raise ValueError("only a running capture can finish")
        if state not in {ScanState.COMPLETED, ScanState.CANCELLED, ScanState.FAILED}:
            raise ValueError("capture must finish in a terminal state")
        self.state = state
        self.error = error
        self.finished_at = utc_timestamp()

    def to_dict(self) -> dict[str, object]:
        value: dict[str, object] = {
            "session_id": self.session_id,
            "state": self.state.value,
            "duration_seconds": self.request.duration_seconds,
            "frequency_hz": self.request.frequency_hz,
            "sample_rate_hz": self.request.sample_rate_hz,
            "format": "cu8",
            "created_at": self.created_at,
            "started_at": self.started_at,
            "finished_at": self.finished_at,
            "backend": self.backend,
            "bytes_written": self.bytes_written,
            "download_path": f"/api/v1/captures/{self.session_id}/data",
        }
        if self.error is not None:
            value["error"] = self.error
        return value


@dataclass(frozen=True)
class BackendRunResult:
    returncode: int | None = None
    cancelled: bool = False
    timed_out: bool = False
    error: str | None = None
