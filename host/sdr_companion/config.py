"""Environment-backed configuration with safe local defaults."""

from __future__ import annotations

import os
from dataclasses import dataclass, field
from pathlib import Path

try:
    from .models import (
        CURATED_FREQUENCIES_HZ,
        DEFAULT_DURATION_SECONDS,
        MAX_DURATION_SECONDS,
        MIN_DURATION_SECONDS,
        ValidationError,
    )
except ImportError:  # Support the repository's requested top-level unittest discovery.
    from models import (  # type: ignore
        CURATED_FREQUENCIES_HZ,
        DEFAULT_DURATION_SECONDS,
        MAX_DURATION_SECONDS,
        MIN_DURATION_SECONDS,
        ValidationError,
    )


def _env_int(name: str, default: int) -> int:
    value = os.environ.get(name)
    if value is None or not value.strip():
        return default
    try:
        return int(value)
    except ValueError as exc:
        raise ValidationError(f"{name} must be an integer") from exc


def _env_bool(name: str, default: bool) -> bool:
    value = os.environ.get(name)
    if value is None or not value.strip():
        return default
    normalized = value.strip().lower()
    if normalized in {"1", "true", "yes", "on"}:
        return True
    if normalized in {"0", "false", "no", "off"}:
        return False
    raise ValidationError(f"{name} must be a boolean")


def _env_text(name: str, default: str) -> str:
    value = os.environ.get(name)
    return value if value is not None and value.strip() else default


@dataclass(frozen=True)
class AppConfig:
    host: str = "127.0.0.1"
    port: int = 8787
    public_url: str = ""
    data_dir: Path = field(default_factory=lambda: Path.home() / ".local/state/openrf-sdr-companion")
    default_duration_seconds: int = DEFAULT_DURATION_SECONDS
    frequencies_hz: tuple[int, ...] = CURATED_FREQUENCIES_HZ
    rtl433_executable: str = "rtl_433"
    rtl_power_executable: str = "rtl_power"
    rtl_tcp_executable: str = "rtl_tcp"
    rtl_sdr_executable: str = "rtl_sdr"
    mosquitto_pub_executable: str = "mosquitto_pub"
    mqtt_enabled: bool = False
    mqtt_host: str = "127.0.0.1"
    mqtt_port: int = 1883
    mqtt_topic_prefix: str = "openrf/explorer/sdr-companion"
    mqtt_username: str | None = None
    mqtt_password: str | None = None
    mqtt_discovery_enabled: bool = False
    mqtt_discovery_prefix: str = "homeassistant"
    discovery_enabled: bool = False
    discovery_interval_seconds: int = 300
    discovery_duration_seconds: int = 10
    ai_enabled: bool = False
    ai_endpoint: str = ""
    ai_model: str = ""
    ai_api_key: str | None = None
    ai_timeout_seconds: int = 8

    def __post_init__(self) -> None:
        if not self.host.strip():
            raise ValidationError("host must not be empty")
        if not 1 <= self.port <= 65535:
            raise ValidationError("port must be between 1 and 65535")
        if not MIN_DURATION_SECONDS <= self.default_duration_seconds <= MAX_DURATION_SECONDS:
            raise ValidationError("default_duration_seconds is outside the safe range")
        if tuple(self.frequencies_hz) != CURATED_FREQUENCIES_HZ:
            raise ValidationError("frequencies_hz must remain the curated default list")
        if not 1 <= self.mqtt_port <= 65535:
            raise ValidationError("mqtt_port must be between 1 and 65535")
        if not self.mqtt_topic_prefix.strip():
            raise ValidationError("mqtt_topic_prefix must not be empty")
        mqtt_prefix = self.mqtt_topic_prefix.strip().strip("/").lower()
        if mqtt_prefix == "openrf" or mqtt_prefix == "openrf/sentinel" or mqtt_prefix.startswith("openrf/sentinel/"):
            raise ValidationError("Explorer MQTT topics cannot use the Sentinel namespace")
        if mqtt_prefix.startswith("openrf/") and not mqtt_prefix.startswith("openrf/explorer/"):
            raise ValidationError("OpenRF Explorer topics must use openrf/explorer/<node>")
        if mqtt_prefix == "openrf/explorer":
            raise ValidationError("OpenRF Explorer topics require a node name")
        if not self.mqtt_discovery_prefix.strip():
            raise ValidationError("mqtt_discovery_prefix must not be empty")
        discovery_prefix = self.mqtt_discovery_prefix.strip().strip("/").lower()
        if discovery_prefix == "openrf" or discovery_prefix.startswith("openrf/"):
            raise ValidationError("MQTT discovery cannot use the OpenRF data namespace")
        if not 30 <= self.discovery_interval_seconds <= 86400:
            raise ValidationError("discovery_interval_seconds must be between 30 and 86400")
        if not 1 <= self.discovery_duration_seconds <= 60:
            raise ValidationError("discovery_duration_seconds must be between 1 and 60")
        if not 1 <= self.ai_timeout_seconds <= 30:
            raise ValidationError("ai_timeout_seconds must be between 1 and 30")
        if self.ai_enabled and (not self.ai_endpoint.strip() or not self.ai_model.strip()):
            raise ValidationError("enabled AI requires ai_endpoint and ai_model")
        if any(char in self.ai_endpoint for char in "\r\n"):
            raise ValidationError("ai_endpoint must not contain newlines")
        if self.public_url and ("\n" in self.public_url or "\r" in self.public_url):
            raise ValidationError("public_url must not contain newlines")

    @classmethod
    def from_env(cls) -> "AppConfig":
        data_dir = Path(
            _env_text(
                "OPENRF_SDR_DATA_DIR",
                str(Path.home() / ".local/state/openrf-sdr-companion"),
            )
        ).expanduser()
        return cls(
            host=_env_text("OPENRF_SDR_HOST", "127.0.0.1"),
            port=_env_int("OPENRF_SDR_PORT", 8787),
            public_url=_env_text("OPENRF_SDR_PUBLIC_URL", "").rstrip("/"),
            data_dir=data_dir,
            default_duration_seconds=_env_int(
                "OPENRF_SDR_DEFAULT_DURATION_SECONDS", DEFAULT_DURATION_SECONDS
            ),
            rtl433_executable=_env_text("OPENRF_SDR_RTL433_EXECUTABLE", "rtl_433"),
            rtl_power_executable=_env_text("OPENRF_SDR_RTL_POWER_EXECUTABLE", "rtl_power"),
            rtl_tcp_executable=_env_text("OPENRF_SDR_RTL_TCP_EXECUTABLE", "rtl_tcp"),
            rtl_sdr_executable=_env_text("OPENRF_SDR_RTL_SDR_EXECUTABLE", "rtl_sdr"),
            mosquitto_pub_executable=_env_text(
                "OPENRF_SDR_MOSQUITTO_PUB_EXECUTABLE", "mosquitto_pub"
            ),
            mqtt_enabled=_env_bool("OPENRF_SDR_MQTT_ENABLED", False),
            mqtt_host=_env_text("OPENRF_SDR_MQTT_HOST", "127.0.0.1"),
            mqtt_port=_env_int("OPENRF_SDR_MQTT_PORT", 1883),
            mqtt_topic_prefix=_env_text(
                "OPENRF_SDR_MQTT_TOPIC_PREFIX", "openrf/explorer/sdr-companion"
            ),
            mqtt_username=os.environ.get("OPENRF_SDR_MQTT_USERNAME") or None,
            mqtt_password=os.environ.get("OPENRF_SDR_MQTT_PASSWORD") or None,
            mqtt_discovery_enabled=_env_bool("OPENRF_SDR_MQTT_DISCOVERY", False),
            mqtt_discovery_prefix=_env_text(
                "OPENRF_SDR_MQTT_DISCOVERY_PREFIX", "homeassistant"
            ),
            discovery_enabled=_env_bool("OPENRF_SDR_DISCOVERY_ENABLED", False),
            discovery_interval_seconds=_env_int("OPENRF_SDR_DISCOVERY_INTERVAL_SECONDS", 300),
            discovery_duration_seconds=_env_int("OPENRF_SDR_DISCOVERY_DURATION_SECONDS", 10),
            ai_enabled=_env_bool("OPENRF_SDR_AI_ENABLED", False),
            ai_endpoint=_env_text("OPENRF_SDR_AI_ENDPOINT", "").rstrip("/"),
            ai_model=_env_text("OPENRF_SDR_AI_MODEL", ""),
            ai_api_key=os.environ.get("OPENRF_SDR_AI_API_KEY") or None,
            ai_timeout_seconds=_env_int("OPENRF_SDR_AI_TIMEOUT_SECONDS", 8),
        )

    def public_dict(self) -> dict[str, object]:
        """Return health-safe configuration metadata without credentials."""

        return {
            "host": self.host,
            "port": self.port,
            "public_url": self.public_url,
            "data_dir": str(self.data_dir),
            "default_duration_seconds": self.default_duration_seconds,
            "frequencies_hz": list(self.frequencies_hz),
            "rtl433_executable_configured": bool(self.rtl433_executable),
            "rtl_power_executable_configured": bool(self.rtl_power_executable),
            "rtl_tcp_executable_configured": bool(self.rtl_tcp_executable),
            "rtl_sdr_executable_configured": bool(self.rtl_sdr_executable),
            "mosquitto_pub_executable_configured": bool(self.mosquitto_pub_executable),
            "mqtt_enabled": self.mqtt_enabled,
            "mqtt_host": self.mqtt_host,
            "mqtt_port": self.mqtt_port,
            "mqtt_topic_prefix": self.mqtt_topic_prefix,
            "mqtt_discovery_enabled": self.mqtt_discovery_enabled,
            "mqtt_discovery_prefix": self.mqtt_discovery_prefix,
            "mqtt_credentials_configured": bool(self.mqtt_username or self.mqtt_password),
            "discovery_enabled": self.discovery_enabled,
            "discovery_interval_seconds": self.discovery_interval_seconds,
            "discovery_duration_seconds": self.discovery_duration_seconds,
            "ai_enabled": self.ai_enabled,
            "ai_configured": bool(self.ai_endpoint and self.ai_model),
            "ai_model": self.ai_model or None,
            "ai_timeout_seconds": self.ai_timeout_seconds,
        }
