"""Deterministic RF fingerprints and explainable interest scoring."""

from __future__ import annotations

import hashlib
import json
import math
from dataclasses import dataclass
from typing import Any, Mapping

try:
    from .evidence import EvidenceRecord
except ImportError:  # Support top-level unittest discovery.
    from evidence import EvidenceRecord  # type: ignore


WEIGHTS = {
    "novelty": 0.30,
    "persistence": 0.25,
    "behavioral_change": 0.20,
    "prominence": 0.15,
    "uncertainty": 0.10,
}


def _bucket(value: Any, size: int) -> int | None:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return None
    if not math.isfinite(float(value)):
        return None
    return int(round(float(value) / size) * size)


def _text(payload: Mapping[str, Any], *keys: str) -> str | None:
    for key in keys:
        value = payload.get(key)
        if value is not None and str(value).strip():
            return str(value).strip().lower()
    return None


def _first(payload: Mapping[str, Any], *keys: str) -> Any:
    return next((payload.get(key) for key in keys if payload.get(key) is not None), None)


@dataclass(frozen=True)
class Fingerprint:
    fingerprint_hash: str
    features: Mapping[str, Any]
    exact_identity: bool


def build_fingerprint(record: EvidenceRecord) -> Fingerprint:
    payload = dict(record.data)
    decoder = _text(payload, "model", "protocol", "decoder")
    device_id = _text(payload, "id", "device_id", "serial")
    modulation = _text(payload, "modulation", "encoding")
    pulse = next((payload.get(key) for key in ("pulse_us", "pulse_width", "symbol_us", "period_us")
                  if payload.get(key) is not None), None)
    duration = next((payload.get(key) for key in ("duration_us", "duration_ms", "burst_duration_us")
                     if payload.get(key) is not None), None)
    bandwidth = _first(payload, "bandwidth_hz", "bandwidth", "bw_hz")
    interval = _first(
        payload,
        "repetition_interval_ms",
        "repeat_interval_ms",
        "interval_ms",
        "period_ms",
    )
    signal = {
        "rssi_dbm": _bucket(_first(payload, "rssi_dbm", "rssi"), 1),
        "power_db": _bucket(payload.get("power_db"), 1),
        "bandwidth_hz": _bucket(bandwidth, 1000),
        "repetition_interval_ms": _bucket(interval, 10),
    }
    feature_keys = tuple(sorted(
        key for key in payload
        if key not in {
            "time", "timestamp", "rssi", "rssi_dbm", "snr", "micros",
            "power_db", "bandwidth_hz", "bandwidth", "bw_hz",
            "repetition_interval_ms", "repeat_interval_ms", "interval_ms", "period_ms",
        }
    ))
    features: dict[str, Any] = {
        "source": record.source,
        "kind": record.kind,
        "frequency_bucket_hz": _bucket(record.frequency_hz, 1000),
        "decoder": decoder,
        "device_id": device_id,
        "modulation": modulation,
        "pulse_bucket": _bucket(pulse, 50),
        "duration_bucket": _bucket(duration, 100),
        "bandwidth_bucket": _bucket(bandwidth, 1000),
        "interval_bucket": _bucket(interval, 10),
        "payload_keys": feature_keys,
        "signal": signal,
    }
    identity_features = {
        key: value
        for key, value in features.items()
        if key not in {"signal", "bandwidth_bucket", "interval_bucket"}
    }
    encoded = json.dumps(identity_features, sort_keys=True, separators=(",", ":"), allow_nan=False)
    digest = hashlib.sha256(encoded.encode("utf-8")).hexdigest()
    return Fingerprint(digest, features, bool(decoder and device_id))


def fingerprint_similarity(left: Mapping[str, Any], right: Mapping[str, Any]) -> float:
    if (
        left.get("decoder") and left.get("decoder") == right.get("decoder") and
        left.get("device_id") and left.get("device_id") == right.get("device_id")
    ):
        return 1.0
    if left.get("frequency_bucket_hz") != right.get("frequency_bucket_hz"):
        return 0.0
    if not left.get("device_id") and left.get("pulse_bucket") != right.get("pulse_bucket"):
        return 0.0
    comparisons = (
        ("decoder", 0.25),
        ("modulation", 0.12),
        ("pulse_bucket", 0.18),
        ("duration_bucket", 0.12),
        ("payload_keys", 0.16),
        ("bandwidth_bucket", 0.08),
        ("interval_bucket", 0.09),
    )
    score = sum(weight for key, weight in comparisons if left.get(key) == right.get(key))
    # Same frequency alone is never enough to merge unknown signals.
    return score if score >= 0.70 else 0.0


def behavior_changed(left: Mapping[str, Any], right: Mapping[str, Any]) -> bool:
    """Detect material RF behavior changes without treating RSSI jitter as behavior."""

    for key in ("modulation", "pulse_bucket", "duration_bucket", "bandwidth_bucket", "interval_bucket"):
        if left.get(key) is not None and right.get(key) is not None and left.get(key) != right.get(key):
            return True
    left_signal = left.get("signal", {})
    right_signal = right.get("signal", {})
    if isinstance(left_signal, Mapping) and isinstance(right_signal, Mapping):
        for key in ("power_db", "rssi_dbm"):
            left_value = left_signal.get(key)
            right_value = right_signal.get(key)
            if isinstance(left_value, (int, float)) and isinstance(right_value, (int, float)):
                if abs(float(left_value) - float(right_value)) >= 12:
                    return True
    return False


@dataclass(frozen=True)
class InterestResult:
    score: float
    components: Mapping[str, float]
    reasons: tuple[str, ...]

    def to_dict(self) -> dict[str, Any]:
        return {
            "score": self.score,
            "components": dict(self.components),
            "reasons": list(self.reasons),
        }


def score_interest(
    observation_count: int,
    decoder_known: bool,
    rssi_dbm: float | None = None,
    behavior_changed: bool = False,
    known_background: bool = False,
) -> InterestResult:
    count = max(1, observation_count)
    components = {
        "novelty": 1.0 if count == 1 else max(0.0, 1.0 - min(count - 1, 10) / 10.0),
        "persistence": min(count / 5.0, 1.0),
        "behavioral_change": 1.0 if behavior_changed else 0.0,
        "prominence": 0.5 if rssi_dbm is None else max(0.0, min(1.0, (rssi_dbm + 120.0) / 60.0)),
        "uncertainty": 0.15 if decoder_known else 1.0,
    }
    score = round(100.0 * sum(WEIGHTS[key] * components[key] for key in WEIGHTS), 2)
    reasons = [
        f"novelty {components['novelty']:.2f}",
        f"persistence {components['persistence']:.2f}",
        f"behavioral change {'observed' if behavior_changed else 'not observed'}",
        f"signal prominence {components['prominence']:.2f}",
        "decoder identity is uncertain" if not decoder_known else "decoder identity is known",
    ]
    if known_background and not behavior_changed:
        score = round(score * 0.25, 2)
        reasons.append("known repetitive background down-ranked")
    return InterestResult(score, components, tuple(reasons))
