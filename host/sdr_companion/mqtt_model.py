"""MQTT topic/payload contracts and an optional safe mosquitto publisher."""

from __future__ import annotations

import json
import re
import select
import socket
import threading
from dataclasses import dataclass
from typing import Any, Mapping

try:
    from .config import AppConfig
    from .evidence import EvidenceRecord
except ImportError:  # Support the repository's requested top-level unittest discovery.
    from config import AppConfig  # type: ignore
    from evidence import EvidenceRecord  # type: ignore


_SAFE_TOPIC_PART = re.compile(r"^[A-Za-z0-9._/-]+$")
_SAFE_SESSION_ID = re.compile(r"^[A-Za-z0-9_-]{1,80}$")


def _copy_payload(value: Mapping[str, Any]) -> dict[str, Any]:
    return dict(value)


@dataclass(frozen=True)
class MqttMessage:
    topic: str
    payload: Mapping[str, Any]
    retain: bool = True


class MqttTopics:
    """Stable topic names; callers cannot inject arbitrary topic path segments."""

    def __init__(self, prefix: str):
        normalized = prefix.strip().strip("/")
        if not normalized or not _SAFE_TOPIC_PART.fullmatch(normalized) or ".." in normalized:
            raise ValueError("MQTT topic prefix contains unsafe characters")
        lowered = normalized.lower()
        if lowered == "openrf" or lowered == "openrf/sentinel" or lowered.startswith("openrf/sentinel/"):
            raise ValueError("Explorer MQTT topics cannot use the Sentinel namespace")
        if lowered.startswith("openrf/") and not lowered.startswith("openrf/explorer/"):
            raise ValueError("OpenRF Explorer topics must use openrf/explorer/<node>")
        if lowered == "openrf/explorer":
            raise ValueError("OpenRF Explorer topics require a node name")
        self.prefix = normalized

    @property
    def availability(self) -> str:
        return f"{self.prefix}/availability"

    @property
    def health(self) -> str:
        return f"{self.prefix}/health"

    @property
    def capabilities(self) -> str:
        return f"{self.prefix}/capabilities"

    @property
    def last_scan(self) -> str:
        return f"{self.prefix}/last_scan"

    @property
    def last_capture(self) -> str:
        return f"{self.prefix}/last_capture"

    @property
    def observations(self) -> str:
        return f"{self.prefix}/observations"

    @property
    def interesting(self) -> str:
        return f"{self.prefix}/interesting"

    def cluster(self, fingerprint_hash: str) -> str:
        return f"{self.prefix}/clusters/{self._session(fingerprint_hash)}"

    @property
    def command_scan_start(self) -> str:
        return f"{self.prefix}/commands/scan/start"

    @property
    def command_scan_cancel(self) -> str:
        return f"{self.prefix}/commands/scan/cancel"

    @property
    def command_capture_start(self) -> str:
        return f"{self.prefix}/commands/capture/start"

    @property
    def command_capture_cancel(self) -> str:
        return f"{self.prefix}/commands/capture/cancel"

    @property
    def command_error(self) -> str:
        return f"{self.prefix}/commands/error"

    def scan_status(self, session_id: str) -> str:
        return f"{self.prefix}/sessions/{self._session(session_id)}/status"

    def scan_evidence(self, session_id: str) -> str:
        return f"{self.prefix}/scans/{self._session(session_id)}/evidence"

    def capture_status(self, session_id: str) -> str:
        return f"{self.prefix}/captures/{self._session(session_id)}/status"

    @staticmethod
    def _session(session_id: str) -> str:
        if not isinstance(session_id, str) or not _SAFE_SESSION_ID.fullmatch(session_id):
            raise ValueError("invalid session_id")
        return session_id


class MqttPayloads:
    @staticmethod
    def availability(state: str) -> str:
        if state not in {"online", "offline"}:
            raise ValueError("availability must be online or offline")
        return state

    @staticmethod
    def health(value: Mapping[str, Any]) -> dict[str, Any]:
        return _copy_payload(value)

    @staticmethod
    def capabilities(value: Mapping[str, Any]) -> dict[str, Any]:
        return _copy_payload(value)

    @staticmethod
    def scan_status(value: Mapping[str, Any]) -> dict[str, Any]:
        return _copy_payload(value)

    @staticmethod
    def evidence(record: EvidenceRecord | Mapping[str, Any]) -> dict[str, Any]:
        if isinstance(record, EvidenceRecord):
            return record.to_dict()
        return _copy_payload(record)

    @staticmethod
    def interesting(value: Mapping[str, Any]) -> dict[str, Any]:
        return _copy_payload(value)

    @staticmethod
    def cluster(value: Mapping[str, Any]) -> dict[str, Any]:
        return _copy_payload(value)


class MqttDiscovery:
    """Home Assistant MQTT discovery messages for health and RF evidence."""

    def __init__(self, discovery_prefix: str, topics: MqttTopics):
        prefix = discovery_prefix.strip().strip("/")
        if not prefix or not _SAFE_TOPIC_PART.fullmatch(prefix) or ".." in prefix:
            raise ValueError("MQTT discovery prefix contains unsafe characters")
        self.discovery_prefix = prefix
        self.topics = topics
        identity_prefix = topics.prefix[7:] if topics.prefix.lower().startswith("openrf/") else topics.prefix
        self.device_id = "openrf_" + re.sub(r"[^A-Za-z0-9]+", "_", identity_prefix).strip("_").lower()
        self.device = {
            "identifiers": [self.device_id],
            "name": "OpenRF SDR Companion",
            "manufacturer": "OpenRF",
            "model": "Host receive-only SDR companion",
        }

    def messages(self) -> tuple[MqttMessage, ...]:
        base = f"{self.discovery_prefix}/sensor/{self.device_id}"
        common = {
            "availability_topic": self.topics.availability,
            "payload_available": "online",
            "payload_not_available": "offline",
            "device": self.device,
        }
        health = {
            **common,
            "name": "OpenRF SDR Companion Health",
            "unique_id": f"{self.device_id}_health",
            "state_topic": self.topics.health,
            "value_template": "{{ value_json.status }}",
            "icon": "mdi:radio-tower",
        }
        capabilities = {
            **common,
            "name": "OpenRF SDR Companion Version",
            "unique_id": f"{self.device_id}_version",
            "state_topic": self.topics.capabilities,
            "value_template": "{{ value_json.service.version }}",
            "icon": "mdi:information-outline",
        }
        scan_state = {
            **common,
            "name": "OpenRF SDR Last Scan",
            "unique_id": f"{self.device_id}_last_scan",
            "state_topic": self.topics.last_scan,
            "json_attributes_topic": self.topics.last_scan,
            "value_template": "{{ value_json.state }}",
            "icon": "mdi:radar",
        }
        scan_evidence = {
            **common,
            "name": "OpenRF SDR Last Scan Evidence",
            "unique_id": f"{self.device_id}_last_scan_evidence",
            "state_topic": self.topics.last_scan,
            "json_attributes_topic": self.topics.last_scan,
            "value_template": "{{ value_json.evidence_count | int(0) }}",
            "unit_of_measurement": "records",
            "icon": "mdi:database-search",
        }
        interesting = {
            **common,
            "name": "OpenRF SDR Interesting Now",
            "unique_id": f"{self.device_id}_interesting",
            "state_topic": self.topics.interesting,
            "json_attributes_topic": self.topics.interesting,
            "value_template": "{{ value_json.items | length }}",
            "unit_of_measurement": "signals",
            "icon": "mdi:radar-enhance",
        }
        capture_state = {
            **common,
            "name": "OpenRF SDR Last I/Q Capture",
            "unique_id": f"{self.device_id}_last_capture",
            "state_topic": self.topics.last_capture,
            "json_attributes_topic": self.topics.last_capture,
            "value_template": "{{ value_json.state }}",
            "icon": "mdi:waveform",
        }
        capture_bytes = {
            **common,
            "name": "OpenRF SDR Capture Bytes",
            "unique_id": f"{self.device_id}_capture_bytes",
            "state_topic": self.topics.last_capture,
            "json_attributes_topic": self.topics.last_capture,
            "value_template": "{{ value_json.bytes_written | int(0) }}",
            "unit_of_measurement": "B",
            "device_class": "data_size",
            "state_class": "measurement",
            "icon": "mdi:file-download-outline",
        }
        start_scan = {
            **common,
            "name": "Start Toytime passive scan",
            "unique_id": f"{self.device_id}_start_scan",
            "command_topic": self.topics.command_scan_start,
            "payload_press": "{}",
            "icon": "mdi:radar",
        }
        cancel_scan = {
            **common,
            "name": "Cancel Toytime passive scan",
            "unique_id": f"{self.device_id}_cancel_scan",
            "command_topic": self.topics.command_scan_cancel,
            "payload_press": "{}",
            "icon": "mdi:stop-circle-outline",
        }
        start_capture = {
            **common,
            "name": "Capture Toytime I/Q",
            "unique_id": f"{self.device_id}_start_capture",
            "command_topic": self.topics.command_capture_start,
            "payload_press": '{"frequency_hz":433920000,"duration_seconds":5,"sample_rate_hz":1024000}',
            "icon": "mdi:waveform",
        }
        cancel_capture = {
            **common,
            "name": "Cancel Toytime I/Q capture",
            "unique_id": f"{self.device_id}_cancel_capture",
            "command_topic": self.topics.command_capture_cancel,
            "payload_press": "{}",
            "icon": "mdi:stop-circle-outline",
        }
        return (
            MqttMessage(f"{base}/health/config", health),
            MqttMessage(f"{base}/version/config", capabilities),
            MqttMessage(f"{base}/last_scan/config", scan_state),
            MqttMessage(f"{base}/scan_evidence/config", scan_evidence),
            MqttMessage(f"{base}/interesting/config", interesting),
            MqttMessage(f"{base}/last_capture/config", capture_state),
            MqttMessage(f"{base}/capture_bytes/config", capture_bytes),
            MqttMessage(f"{self.discovery_prefix}/button/{self.device_id}/start_scan/config", start_scan),
            MqttMessage(f"{self.discovery_prefix}/button/{self.device_id}/cancel_scan/config", cancel_scan),
            MqttMessage(f"{self.discovery_prefix}/button/{self.device_id}/start_capture/config", start_capture),
            MqttMessage(f"{self.discovery_prefix}/button/{self.device_id}/cancel_capture/config", cancel_capture),
        )


def _remaining_length(value: int) -> bytes:
    encoded = bytearray()
    while True:
        byte = value % 128
        value //= 128
        if value:
            byte |= 0x80
        encoded.append(byte)
        if not value:
            return bytes(encoded)


def _mqtt_text(value: str) -> bytes:
    encoded = value.encode("utf-8")
    if len(encoded) > 65535:
        raise ValueError("MQTT text value is too long")
    return len(encoded).to_bytes(2, "big") + encoded


class MqttPublisher:
    """Small MQTT 3.1.1 publisher that keeps credentials out of process argv."""

    def __init__(self, config: AppConfig):
        self.config = config
        self.topics = MqttTopics(config.mqtt_topic_prefix)
        self._last_error: str | None = None
        self._connected = False
        self._messages_sent = 0
        self._socket: socket.socket | None = None
        self._lock = threading.RLock()
        self._keepalive_stop = threading.Event()
        self._keepalive_thread: threading.Thread | None = None
        self._reader_thread: threading.Thread | None = None
        self._command_handler: Any = None
        self._packet_id = 1

    def health(self) -> dict[str, Any]:
        if not self.config.mqtt_enabled:
            return {
                "status": "disabled",
                "enabled": False,
                "publisher_available": False,
                "reason": "MQTT is not configured",
            }
        result: dict[str, Any] = {
            "status": "ok" if self._connected and self._last_error is None else "degraded",
            "enabled": True,
            "publisher_available": True,
            "connected": self._connected,
            "messages_sent": self._messages_sent,
        }
        if self._last_error is not None:
            result["reason"] = self._last_error
        elif not self._connected:
            result["reason"] = "MQTT broker connection has not been established"
        return result

    def publish(self, topic: str, payload: Mapping[str, Any] | str, retain: bool = True) -> bool:
        if not self.config.mqtt_enabled:
            return False
        if not isinstance(topic, str) or not _SAFE_TOPIC_PART.fullmatch(topic) or ".." in topic:
            self._last_error = "unsafe MQTT topic rejected"
            return False
        if not self._topic_allowed(topic):
            self._last_error = "MQTT topic is outside the Explorer namespace"
            return False
        if isinstance(payload, str):
            encoded = payload
        else:
            try:
                encoded = json.dumps(payload, sort_keys=True, separators=(",", ":"), allow_nan=False)
            except (TypeError, ValueError):
                self._last_error = "MQTT payload was not JSON serializable"
                return False

        with self._lock:
            try:
                mqtt_socket = self._ensure_connected()
                body = _mqtt_text(topic) + encoded.encode("utf-8")
                header = bytes([0x31 if retain else 0x30]) + _remaining_length(len(body))
                mqtt_socket.sendall(header + body)
            except (OSError, ValueError, TimeoutError):
                self._close_socket()
                self._last_error = "MQTT socket could not publish"
                return False
            self._messages_sent += 1
            self._last_error = None
            return True

    def _topic_allowed(self, topic: str) -> bool:
        explorer_prefix = self.topics.prefix
        if topic == explorer_prefix or topic.startswith(explorer_prefix + "/"):
            return True
        discovery_prefix = self.config.mqtt_discovery_prefix.strip().strip("/")
        if topic == discovery_prefix or topic.startswith(discovery_prefix + "/"):
            return True
        return False

    def close(self) -> None:
        self._keepalive_stop.set()
        if self._keepalive_thread is not None and self._keepalive_thread is not threading.current_thread():
            self._keepalive_thread.join(timeout=1)
        with self._lock:
            self._close_socket()

    def set_command_handler(self, handler: Any) -> None:
        """Subscribe to the fixed HA command topics without exposing arbitrary MQTT paths."""

        with self._lock:
            self._command_handler = handler
            if self._socket is not None:
                self._send_command_subscriptions(self._socket)

    def _ensure_connected(self) -> socket.socket:
        if self._socket is not None:
            return self._socket
        mqtt_socket = socket.create_connection(
            (self.config.mqtt_host, self.config.mqtt_port), timeout=5
        )
        mqtt_socket.settimeout(5)
        client_id = self.topics.prefix.replace("/", "-")
        flags = 0x02 | 0x04 | 0x20  # clean session + retained offline LWT
        payload = _mqtt_text(client_id) + _mqtt_text(self.topics.availability) + _mqtt_text("offline")
        if self.config.mqtt_username:
            flags |= 0x80
            payload += _mqtt_text(self.config.mqtt_username)
        if self.config.mqtt_password:
            flags |= 0x40
            payload += _mqtt_text(self.config.mqtt_password)
        variable = b"\x00\x04MQTT" + bytes([4, flags]) + (15).to_bytes(2, "big")
        mqtt_socket.sendall(b"\x10" + _remaining_length(len(variable) + len(payload)) + variable + payload)
        response = mqtt_socket.recv(4)
        if response != b"\x20\x02\x00\x00":
            mqtt_socket.close()
            raise OSError("MQTT broker rejected the connection")
        self._socket = mqtt_socket
        self._connected = True
        if self._command_handler is not None:
            self._send_command_subscriptions(mqtt_socket)
            self._start_reader()
        if self._keepalive_thread is None or not self._keepalive_thread.is_alive():
            self._keepalive_thread = threading.Thread(
                target=self._keepalive_loop,
                name="openrf-mqtt-keepalive",
                daemon=True,
            )
            self._keepalive_thread.start()
        return mqtt_socket

    def _send_command_subscriptions(self, mqtt_socket: socket.socket) -> None:
        topics = (
            self.topics.command_scan_start,
            self.topics.command_scan_cancel,
            self.topics.command_capture_start,
            self.topics.command_capture_cancel,
        )
        packet_id = self._packet_id
        self._packet_id = 1 if packet_id >= 65535 else packet_id + 1
        body = packet_id.to_bytes(2, "big") + b"".join(_mqtt_text(topic) + b"\x00" for topic in topics)
        mqtt_socket.sendall(b"\x82" + _remaining_length(len(body)) + body)

    def _start_reader(self) -> None:
        if self._reader_thread is not None and self._reader_thread.is_alive():
            return
        if self._socket is None or not hasattr(self._socket, "fileno"):
            return
        self._reader_thread = threading.Thread(
            target=self._reader_loop,
            name="openrf-mqtt-reader",
            daemon=True,
        )
        self._reader_thread.start()

    def _reader_loop(self) -> None:
        while not self._keepalive_stop.is_set():
            with self._lock:
                mqtt_socket = self._socket
            if mqtt_socket is None:
                if self._keepalive_stop.wait(1):
                    return
                continue
            try:
                ready, _, _ = select.select([mqtt_socket], [], [], 1)
                if not ready:
                    continue
                packet_type, payload = self._read_packet(mqtt_socket)
                if packet_type != 3 or len(payload) < 2:
                    continue
                topic_length = int.from_bytes(payload[:2], "big")
                if len(payload) < 2 + topic_length:
                    continue
                topic = payload[2 : 2 + topic_length].decode("utf-8", errors="replace")
                message = payload[2 + topic_length :].decode("utf-8", errors="replace")
                handler = self._command_handler
                if handler is not None:
                    print(f"MQTT command received: {topic}", flush=True)
                    handler(topic, message)
            except (OSError, ValueError) as exc:
                print(f"MQTT reader stopped: {type(exc).__name__}", flush=True)
                with self._lock:
                    if mqtt_socket is self._socket:
                        self._close_socket()

    @staticmethod
    def _read_packet(mqtt_socket: socket.socket) -> tuple[int, bytes]:
        header = mqtt_socket.recv(1)
        if len(header) != 1:
            raise OSError("MQTT socket closed")
        multiplier = 1
        remaining = 0
        for _ in range(4):
            encoded = mqtt_socket.recv(1)
            if len(encoded) != 1:
                raise OSError("MQTT packet length was truncated")
            remaining += (encoded[0] & 0x7F) * multiplier
            if not encoded[0] & 0x80:
                break
            multiplier *= 128
        else:
            raise ValueError("MQTT packet length is invalid")
        payload = bytearray()
        while len(payload) < remaining:
            chunk = mqtt_socket.recv(remaining - len(payload))
            if not chunk:
                raise OSError("MQTT packet payload was truncated")
            payload.extend(chunk)
        return header[0] >> 4, bytes(payload)

    def _close_socket(self) -> None:
        mqtt_socket, self._socket = self._socket, None
        self._connected = False
        if mqtt_socket is None:
            return
        try:
            mqtt_socket.sendall(b"\xE0\x00")
        except OSError:
            pass
        try:
            mqtt_socket.close()
        except OSError:
            pass

    def _keepalive_loop(self) -> None:
        while not self._keepalive_stop.wait(10):
            with self._lock:
                mqtt_socket = self._socket
                if mqtt_socket is None:
                    continue
                try:
                    mqtt_socket.sendall(b"\xC0\x00")
                except (OSError, TimeoutError):
                    self._close_socket()
                    self._last_error = "MQTT keepalive failed"

    def publish_discovery(self) -> int:
        if not self.config.mqtt_enabled or not self.config.mqtt_discovery_enabled:
            return 0
        count = 0
        for message in MqttDiscovery(self.config.mqtt_discovery_prefix, self.topics).messages():
            if self.publish(message.topic, message.payload, retain=message.retain):
                count += 1
        return count
