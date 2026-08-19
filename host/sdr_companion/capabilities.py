"""Capability and limitation reporting for the local service."""

from __future__ import annotations

from typing import Any

try:
    from .backends import BackendManager
    from .config import AppConfig
    from .version import PRODUCT_VERSION
    from .models import (
        CAPTURE_SAMPLE_RATES_HZ,
        DEFAULT_CAPTURE_DURATION_SECONDS,
        DEFAULT_CAPTURE_SAMPLE_RATE_HZ,
        MAX_CAPTURE_BYTES,
        MAX_CAPTURE_DURATION_SECONDS,
        MAX_DURATION_SECONDS,
        MIN_CAPTURE_DURATION_SECONDS,
        MIN_DURATION_SECONDS,
    )
except ImportError:  # Support the repository's requested top-level unittest discovery.
    from backends import BackendManager  # type: ignore
    from config import AppConfig  # type: ignore
    from version import PRODUCT_VERSION  # type: ignore
    from models import (  # type: ignore
        CAPTURE_SAMPLE_RATES_HZ,
        DEFAULT_CAPTURE_DURATION_SECONDS,
        DEFAULT_CAPTURE_SAMPLE_RATE_HZ,
        MAX_CAPTURE_BYTES,
        MAX_CAPTURE_DURATION_SECONDS,
        MAX_DURATION_SECONDS,
        MIN_CAPTURE_DURATION_SECONDS,
        MIN_DURATION_SECONDS,
    )


SERVICE_NAME = "openrf-sdr-companion"
SERVICE_VERSION = PRODUCT_VERSION


class CapabilityProvider:
    def __init__(self, config: AppConfig, backends: BackendManager, mqtt_health: dict[str, Any] | None = None):
        self.config = config
        self.backends = backends
        self.mqtt_health = mqtt_health or {
            "status": "disabled",
            "enabled": False,
            "publisher_available": False,
            "reason": "MQTT is not configured",
        }

    def document(self) -> dict[str, Any]:
        select_capture = getattr(self.backends, "select_capture", None)
        capture_supported = bool(select_capture and select_capture() is not None)
        return {
            "service": {
                "name": SERVICE_NAME,
                "version": SERVICE_VERSION,
                "receive_only": True,
                "binding_default": "127.0.0.1",
                "console_path": "/",
                "public_url": self.config.public_url,
            },
            "scan": {
                "supported": True,
                "min_duration_seconds": MIN_DURATION_SECONDS,
                "max_duration_seconds": MAX_DURATION_SECONDS,
                "default_duration_seconds": self.config.default_duration_seconds,
                "max_frequencies": len(self.config.frequencies_hz),
                "default_frequencies_hz": list(self.config.frequencies_hz),
                "one_active_session": True,
                "evidence_format": "JSONL",
                "api": [
                    "POST /api/v1/scans",
                    "GET /api/v1/scans/{session_id}",
                    "GET /api/v1/sessions",
                    "GET /api/v1/evidence/{session_id}",
                    "GET /api/v1/evidence/{session_id}/download",
                    "POST /api/v1/scans/{session_id}/cancel",
                ],
            },
            "capture": {
                "supported": capture_supported,
                "min_duration_seconds": MIN_CAPTURE_DURATION_SECONDS,
                "max_duration_seconds": MAX_CAPTURE_DURATION_SECONDS,
                "default_duration_seconds": DEFAULT_CAPTURE_DURATION_SECONDS,
                "sample_rates_hz": list(CAPTURE_SAMPLE_RATES_HZ),
                "default_sample_rate_hz": DEFAULT_CAPTURE_SAMPLE_RATE_HZ,
                "max_bytes": MAX_CAPTURE_BYTES,
                "format": "cu8 unsigned 8-bit interleaved I/Q",
                "one_active_session": True,
                "api": [
                    "POST /api/v1/captures",
                    "GET /api/v1/captures/{session_id}",
                    "GET /api/v1/captures/{session_id}/data",
                    "POST /api/v1/captures/{session_id}/cancel",
                ],
            },
            "discovery": {
                "supported": True,
                "receive_only": True,
                "default_enabled": self.config.discovery_enabled,
                "api": ["GET /api/v1/discovery", "POST /api/v1/discovery"],
            },
            "catalog": {
                "persistent": True,
                "api": [
                    "GET /api/v1/interest",
                    "GET /api/v1/catalog/observations",
                    "GET /api/v1/known-devices",
                    "POST /api/v1/known-devices",
                ],
            },
            "ai": {
                "enabled": self.config.ai_enabled,
                "configured": bool(self.config.ai_endpoint and self.config.ai_model),
                "authoritative": False,
                "api": ["POST /api/v1/interest/{cluster_id}/explain"],
                "allowed_actions": [
                    "none", "observe_longer", "capture_iq", "run_decoder", "manual_review"
                ],
            },
            "backends": self.backends.health(),
            "mqtt": dict(self.mqtt_health),
            "limitations": [
                "No transmit, replay, enrollment, or arbitrary command interface is exposed.",
                "A decoded rtl_433 record is evidence and is not automatically a trusted device event.",
                "rtl_power records are spectrum evidence and do not identify a device.",
                "rtl_tcp is reported for availability and health only; raw capture uses rtl_sdr.",
                "USB hardware availability is confirmed only when the selected scan tool starts.",
            ],
        }
