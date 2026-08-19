"""Single-active-session scan and raw-I/Q capture lifecycle service."""

from __future__ import annotations

import hashlib
import json
import threading
import uuid
from dataclasses import dataclass
from typing import Any, Mapping

try:
    from .ai import AIError, provider_for_config
    from .backends import BackendManager, ProcessHandle
    from .capabilities import CapabilityProvider, SERVICE_NAME, SERVICE_VERSION
    from .config import AppConfig
    from .db import DatabaseError, ExplorerDatabase
    from .evidence import EvidenceRecord, EvidenceStore
    from .fingerprint import behavior_changed, build_fingerprint, fingerprint_similarity, score_interest
    from .models import (
        BackendRunResult,
        CaptureRequest,
        CaptureSession,
        ScanRequest,
        ScanSession,
        ScanState,
        ValidationError,
    )
    from .mqtt_model import MqttPayloads, MqttPublisher
    from .scheduler import DiscoveryScheduler
except ImportError:  # Support the repository's requested top-level unittest discovery.
    from ai import AIError, provider_for_config  # type: ignore
    from backends import BackendManager, ProcessHandle  # type: ignore
    from capabilities import CapabilityProvider, SERVICE_NAME, SERVICE_VERSION  # type: ignore
    from config import AppConfig  # type: ignore
    from db import DatabaseError, ExplorerDatabase  # type: ignore
    from evidence import EvidenceRecord, EvidenceStore  # type: ignore
    from fingerprint import behavior_changed, build_fingerprint, fingerprint_similarity, score_interest  # type: ignore
    from models import (  # type: ignore
        BackendRunResult,
        CaptureRequest,
        CaptureSession,
        ScanRequest,
        ScanSession,
        ScanState,
        ValidationError,
    )
    from mqtt_model import MqttPayloads, MqttPublisher  # type: ignore
    from scheduler import DiscoveryScheduler  # type: ignore


class ActiveScanError(RuntimeError):
    """Raised when a second scan is requested while one is running."""


class UnknownSessionError(KeyError):
    """Raised when an API references a session that this process does not know."""


class CaptureNotReadyError(RuntimeError):
    """Raised when a capture exists but its raw artifact is not downloadable yet."""


class StorageHighWatermarkError(RuntimeError):
    """Raised before a raw capture could push Explorer storage past its limit."""


@dataclass
class _ScanJob:
    session_id: str
    cancel_event: threading.Event
    process_handle: ProcessHandle | None = None
    thread: threading.Thread | None = None


@dataclass
class _CaptureJob:
    session_id: str
    cancel_event: threading.Event
    process_handle: ProcessHandle | None = None
    thread: threading.Thread | None = None


class ScanService:
    """Own the bounded scan state and keep persistence/MQTT side effects narrow."""

    def __init__(
        self,
        config: AppConfig | None = None,
        backend_manager: BackendManager | Any | None = None,
        evidence_store: EvidenceStore | None = None,
        database: ExplorerDatabase | None = None,
        publisher: MqttPublisher | Any | None = None,
    ):
        self.config = config or AppConfig.from_env()
        self.backends = backend_manager or BackendManager(self.config)
        self.evidence = evidence_store or EvidenceStore(self.config.data_dir)
        self.database = database or ExplorerDatabase(
            self.config.data_dir / "catalog.sqlite3",
            storage_paths=(
                self.evidence.evidence_dir,
                self.evidence.capture_dir,
                self.evidence.session_dir,
            ),
        )
        self.ai = provider_for_config(self.config)
        self.publisher = publisher or MqttPublisher(self.config)
        self._lock = threading.RLock()
        self._sessions: dict[str, ScanSession] = {}
        self._jobs: dict[str, _ScanJob] = {}
        self._capture_sessions: dict[str, CaptureSession] = {}
        self._capture_jobs: dict[str, _CaptureJob] = {}
        self._active_id: str | None = None
        self._active_capture_id: str | None = None
        self._started = False
        self._last_session_id: str | None = None
        self._last_capture_id: str | None = None
        self.scheduler = DiscoveryScheduler(
            self.start_scan,
            self.database.health,
            self.config.frequencies_hz,
            self.config.discovery_duration_seconds,
            self.config.discovery_interval_seconds,
        )

    def start(self) -> None:
        with self._lock:
            if self._started:
                return
            self._started = True
        set_command_handler = getattr(self.publisher, "set_command_handler", None)
        if callable(set_command_handler):
            set_command_handler(self._handle_mqtt_command)
        if self.config.discovery_enabled:
            self.scheduler.start()
        self._publish_system_state("online")

    def stop(self) -> None:
        with self._lock:
            if not self._started:
                return
            active_id = self._active_id
            active_capture_id = self._active_capture_id
        self.scheduler.stop()
        if active_id is not None:
            self.cancel_scan(active_id)
            with self._lock:
                job = self._jobs.get(active_id)
            if job is not None and job.thread is not None:
                job.thread.join(timeout=2.0)
        if active_capture_id is not None:
            self.cancel_capture(active_capture_id)
            with self._lock:
                job = self._capture_jobs.get(active_capture_id)
            if job is not None and job.thread is not None:
                job.thread.join(timeout=2.0)
        self._safe_publish(
            self.publisher.topics.availability,
            MqttPayloads.availability("offline"),
        )
        close_publisher = getattr(self.publisher, "close", None)
        if callable(close_publisher):
            close_publisher()
        with self._lock:
            self._started = False

    def start_scan(self, payload: dict[str, Any] | None) -> ScanSession:
        if not self._started:
            self.start()
        request = ScanRequest.from_payload(payload)
        with self._lock:
            if self._active_id is not None or self._active_capture_id is not None:
                if self._active_capture_id is not None:
                    active_capture = self._capture_sessions.get(self._active_capture_id)
                    if active_capture is not None and active_capture.state is ScanState.RUNNING:
                        raise ActiveScanError("another scan or capture is already running")
                    self._active_capture_id = None
            if self._active_id is not None:
                active = self._sessions.get(self._active_id)
                if active is not None and active.state is ScanState.RUNNING:
                    raise ActiveScanError("another scan or capture is already running")
                self._active_id = None

            session = ScanSession(session_id=uuid.uuid4().hex, request=request)
            session.mark_running()
            job = _ScanJob(session.session_id, threading.Event())
            self._sessions[session.session_id] = session
            self._jobs[session.session_id] = job
            self._active_id = session.session_id
            self._last_session_id = session.session_id
            worker = threading.Thread(
                target=self._run_job,
                args=(session.session_id, job),
                name=f"sdr-scan-{session.session_id[:8]}",
                daemon=True,
            )
            job.thread = worker
        self._publish_scan_status(session)
        self._persist_session("scan", session)
        worker.start()
        return session

    def start_capture(self, payload: dict[str, Any] | None) -> CaptureSession:
        if not self._started:
            self.start()
        request = CaptureRequest.from_payload(payload)
        if self.database.health().get("high_watermark"):
            raise StorageHighWatermarkError(
                "Explorer storage is at its high-watermark; capture is paused until retention is enforced"
            )
        with self._lock:
            if self._active_id is not None or self._active_capture_id is not None:
                active_scan = self._sessions.get(self._active_id) if self._active_id else None
                active_capture = (
                    self._capture_sessions.get(self._active_capture_id)
                    if self._active_capture_id
                    else None
                )
                if (active_scan and active_scan.state is ScanState.RUNNING) or (
                    active_capture and active_capture.state is ScanState.RUNNING
                ):
                    raise ActiveScanError("another scan or capture is already running")
                self._active_id = None
                self._active_capture_id = None

            session = CaptureSession(session_id=uuid.uuid4().hex, request=request)
            session.mark_running()
            job = _CaptureJob(session.session_id, threading.Event())
            self._capture_sessions[session.session_id] = session
            self._capture_jobs[session.session_id] = job
            self._active_capture_id = session.session_id
            self._last_capture_id = session.session_id
            worker = threading.Thread(
                target=self._run_capture,
                args=(session.session_id, job),
                name=f"sdr-capture-{session.session_id[:8]}",
                daemon=True,
            )
            job.thread = worker
        self._publish_capture_status(session)
        self._persist_session("capture", session)
        worker.start()
        return session

    def cancel_scan(self, session_id: str) -> ScanSession:
        with self._lock:
            session = self._sessions.get(session_id)
            if session is None:
                raise UnknownSessionError(session_id)
            if session.state is not ScanState.RUNNING:
                return session
            job = self._jobs[session_id]
            job.cancel_event.set()
            process_handle = job.process_handle
        if process_handle is not None:
            process_handle.cancel()
        return session

    def cancel_capture(self, session_id: str) -> CaptureSession:
        with self._lock:
            session = self._capture_sessions.get(session_id)
            if session is None:
                raise UnknownSessionError(session_id)
            if session.state is not ScanState.RUNNING:
                return session
            job = self._capture_jobs[session_id]
            job.cancel_event.set()
            process_handle = job.process_handle
        if process_handle is not None:
            process_handle.cancel()
        return session

    def get_session(self, session_id: str) -> ScanSession:
        with self._lock:
            try:
                return self._sessions[session_id]
            except KeyError as exc:
                raise UnknownSessionError(session_id) from exc

    def get_evidence(self, session_id: str) -> list[EvidenceRecord]:
        return self.evidence.read(session_id)

    def evidence_path(self, session_id: str):
        """Return the service-owned JSONL path after validating its session id."""

        return self.evidence.evidence_path(session_id)

    def list_sessions(self, limit: int = 25) -> list[dict[str, Any]]:
        """Return recent in-process scan/capture sessions with beginner links."""

        if isinstance(limit, bool) or not isinstance(limit, int):
            raise ValidationError("limit must be an integer")
        limit = max(1, min(limit, 100))
        with self._lock:
            values: list[tuple[str, str, dict[str, Any]]] = []
            for session in self._sessions.values():
                values.append((session.created_at, "scan", self._scan_payload(session)))
            for capture in self._capture_sessions.values():
                values.append((capture.created_at, "capture", self._capture_payload(capture)))
            live_ids = {value[2].get("session_id") for value in values}
        read_sessions = getattr(self.evidence, "read_sessions", None)
        if callable(read_sessions):
            for persisted in read_sessions():
                if persisted.get("session_id") in live_ids:
                    continue
                kind = str(persisted.get("kind", "scan"))
                value = dict(persisted)
                value["links"] = self._session_links(str(value["session_id"]), kind)
                values.append((str(value.get("created_at", "")), kind, value))
        values.sort(key=lambda item: item[0], reverse=True)
        sessions: list[dict[str, Any]] = []
        for _created_at, kind, value in values[:limit]:
            item = dict(value)
            item["kind"] = kind
            sessions.append(item)
        return sessions

    def get_capture(self, session_id: str) -> CaptureSession:
        with self._lock:
            try:
                return self._capture_sessions[session_id]
            except KeyError as exc:
                raise UnknownSessionError(session_id) from exc

    def capture_path(self, session_id: str):
        """Return the service-owned artifact path for an active capture worker."""

        return self.evidence.capture_path(session_id)

    def capture_download_path(self, session_id: str):
        """Return a completed capture artifact path, including after a restart."""

        artifact = self.capture_path(session_id)
        with self._lock:
            capture = self._capture_sessions.get(session_id)
        if capture is not None:
            if capture.state is not ScanState.COMPLETED:
                raise CaptureNotReadyError("capture data is not available yet")
            return artifact

        read_sessions = getattr(self.evidence, "read_sessions", None)
        if callable(read_sessions):
            for persisted in read_sessions():
                if (
                    persisted.get("session_id") == session_id
                    and persisted.get("kind") == "capture"
                ):
                    if persisted.get("state") != ScanState.COMPLETED.value:
                        raise CaptureNotReadyError("capture data is not available yet")
                    return artifact
        raise UnknownSessionError(session_id)

    def capabilities(self) -> dict[str, Any]:
        value = CapabilityProvider(
            self.config,
            self.backends,
            mqtt_health=self._publisher_health(),
        ).document()
        value["catalog"] = self.database.health()
        value["discovery"] = self.scheduler.status()
        value["ai"] = self.ai.status()
        return value

    def health(self) -> dict[str, Any]:
        backend_health = self.backends.health()
        mqtt_health = self._publisher_health()
        reasons: list[str] = []
        if backend_health.get("status") == "degraded":
            reasons.append(str(backend_health.get("reason", "SDR backend is degraded")))
        if mqtt_health.get("status") == "degraded":
            reasons.append(str(mqtt_health.get("reason", "MQTT is degraded")))
        catalog_health = self.database.health()
        if catalog_health.get("status") == "degraded":
            reasons.append("Explorer catalog is at its storage high-watermark")
        with self._lock:
            active_id = self._active_id or self._active_capture_id
            state = "running" if active_id is not None else "idle"
            last_session_id = self._last_session_id
        value: dict[str, Any] = {
            "status": "degraded" if reasons else "ok",
            "service": SERVICE_NAME,
            "version": SERVICE_VERSION,
            "receive_only": True,
            "state": state,
            "active_session_id": active_id,
            "last_session_id": last_session_id,
            "active_capture_id": self._active_capture_id,
            "last_capture_id": self._last_capture_id,
            "backends": backend_health,
            "mqtt": mqtt_health,
            "catalog": catalog_health,
            "discovery": self.scheduler.status(),
            "ai": self.ai.status(),
            "console_url": self.config.public_url or "/",
        }
        if reasons:
            value["reasons"] = reasons
        return value

    def discovery_status(self) -> dict[str, Any]:
        return self.scheduler.status()

    def configure_discovery(self, payload: Mapping[str, Any] | None) -> dict[str, Any]:
        body = payload or {}
        enabled = body.get("enabled", self.scheduler.enabled)
        if not isinstance(enabled, bool):
            raise ValidationError("enabled must be a boolean")
        interval = body.get("interval_seconds")
        duration = body.get("duration_seconds")
        frequencies = body.get("frequencies_hz")
        if interval is not None and (isinstance(interval, bool) or not isinstance(interval, (int, float))):
            raise ValidationError("interval_seconds must be numeric")
        if duration is not None and (isinstance(duration, bool) or not isinstance(duration, int)):
            raise ValidationError("duration_seconds must be an integer")
        normalized_frequencies = None
        if frequencies is not None:
            if not isinstance(frequencies, list):
                raise ValidationError("frequencies_hz must be a list")
            normalized_frequencies = ScanRequest.from_payload({
                "duration_seconds": duration or self.config.discovery_duration_seconds,
                "frequencies_hz": frequencies,
            }).frequencies_hz
        self.scheduler.configure(enabled, interval, duration, normalized_frequencies)
        return self.scheduler.status()

    def interesting_now(self, limit: int = 50) -> list[dict[str, Any]]:
        values: list[dict[str, Any]] = []
        for row in self.database.list_interest(limit):
            item = dict(row)
            for key in ("components_json", "reasons_json"):
                target = "components" if key == "components_json" else "reasons"
                try:
                    item[target] = json.loads(item.pop(key))
                except (TypeError, json.JSONDecodeError):
                    item[target] = {} if target == "components" else []
            values.append(item)
        return values

    def catalog_observations(self, limit: int = 100) -> list[dict[str, Any]]:
        return self.database.list_observations(limit)

    def catalog_clusters(self, limit: int = 100) -> list[dict[str, Any]]:
        values = []
        for row in self.database.list_clusters(limit):
            item = dict(row)
            try:
                evidence_ids = [int(value) for value in json.loads(item["evidence_ids_json"])]
            except (KeyError, TypeError, ValueError, json.JSONDecodeError):
                evidence_ids = []
            item["evidence_count"] = len(evidence_ids)
            item["activity_histogram"] = self.database.activity_histogram(evidence_ids)
            values.append(item)
        return values

    def catalog_activity(self, cluster_id: str | None = None) -> list[dict[str, int]]:
        if cluster_id:
            cluster = self.database.get_cluster(cluster_id)
            if cluster is None:
                raise ValidationError("interest cluster was not found")
            try:
                evidence_ids = [int(value) for value in json.loads(cluster["evidence_ids_json"])]
            except (KeyError, TypeError, ValueError, json.JSONDecodeError) as exc:
                raise ValidationError("interest evidence is malformed") from exc
            return self.database.activity_histogram(evidence_ids)
        return self.database.activity_histogram()

    def known_devices(self) -> list[dict[str, Any]]:
        return self.database.list_known_devices()

    def confirm_known_device(self, payload: Mapping[str, Any] | None) -> dict[str, Any]:
        body = payload or {}
        device_id = body.get("device_id")
        label = body.get("label")
        identity = body.get("identity", {})
        if not isinstance(device_id, str) or not device_id.strip():
            raise ValidationError("device_id is required")
        if not isinstance(label, str) or not label.strip():
            raise ValidationError("label is required")
        if not isinstance(identity, Mapping):
            raise ValidationError("identity must be an object")
        expected = body.get("expected_behavior")
        if expected is not None and not isinstance(expected, str):
            raise ValidationError("expected_behavior must be text")
        self.database.confirm_known_device(device_id.strip(), label.strip(), identity, expected)
        return {"device_id": device_id.strip(), "label": label.strip(), "confirmed": True}

    def explain_interest(self, cluster_id: str) -> dict[str, Any]:
        if not isinstance(cluster_id, str) or not cluster_id.strip() or len(cluster_id) > 120:
            raise ValidationError("cluster_id is invalid")
        cluster = self.database.get_cluster(cluster_id.strip())
        if cluster is None:
            raise ValidationError("interest cluster was not found")
        try:
            evidence_ids = [int(item) for item in json.loads(cluster["evidence_ids_json"])]
        except (KeyError, TypeError, ValueError, json.JSONDecodeError) as exc:
            raise ValidationError("interest evidence is malformed") from exc
        observations = self.database.get_observations(evidence_ids)
        if not observations:
            raise ValidationError("interest cluster has no evidence")
        evidence: list[dict[str, Any]] = []
        for observation in observations:
            try:
                raw = json.loads(observation["raw_json"])
            except (KeyError, TypeError, json.JSONDecodeError):
                raw = {"raw_json": str(observation.get("raw_json", ""))[:20000]}
            evidence.append({
                "observation_id": observation["observation_id"],
                "observed_at": observation["observed_at"],
                "source": observation["source"],
                "kind": observation["kind"],
                "frequency_hz": observation["frequency_hz"],
                "data": raw,
            })
        context = {
            "cluster_id": cluster_id,
            "fingerprint_hash": cluster["fingerprint_hash"],
            "observations": evidence,
        }
        cache_key = hashlib.sha256(
            json.dumps(context, sort_keys=True, separators=(",", ":"), allow_nan=False).encode("utf-8")
        ).hexdigest()
        cached = self.database.get_ai_explanation(cache_key)
        if cached is not None:
            return {
                "status": "cached",
                "cache_key": cache_key,
                "authoritative": False,
                "explanation": cached["response"],
            }
        if not self.config.ai_enabled:
            return {
                "status": "disabled",
                "cache_key": cache_key,
                "authoritative": False,
                "reason": "AI explanations are disabled; Explorer evidence remains available for manual review",
            }
        response = self.ai.explain(context, evidence_ids)
        self.database.save_ai_explanation(cache_key, cluster["fingerprint_hash"], response)
        return {
            "status": "completed",
            "cache_key": cache_key,
            "authoritative": False,
            "explanation": response,
        }

    def _publisher_health(self) -> dict[str, Any]:
        try:
            return dict(self.publisher.health())
        except Exception:
            return {
                "status": "degraded",
                "enabled": True,
                "publisher_available": False,
                "reason": "MQTT publisher health is unavailable",
            }

    def _public_url(self, path: str) -> str:
        base = self.config.public_url.rstrip("/")
        return f"{base}{path}" if base else path

    def _session_links(self, session_id: str, kind: str) -> dict[str, str]:
        if kind == "capture":
            return {
                "console": self._public_url("/"),
                "session": self._public_url(f"/api/v1/captures/{session_id}"),
                "download": self._public_url(f"/api/v1/captures/{session_id}/data"),
            }
        return {
            "console": self._public_url("/"),
            "session": self._public_url(f"/api/v1/scans/{session_id}"),
            "evidence": self._public_url(f"/api/v1/evidence/{session_id}"),
            "evidence_download": self._public_url(
                f"/api/v1/evidence/{session_id}/download"
            ),
        }

    def _scan_payload(self, session: ScanSession) -> dict[str, Any]:
        value = dict(session.to_dict())
        session_id = session.session_id
        value["links"] = self._session_links(session_id, "scan")
        return value

    def _capture_payload(self, session: CaptureSession) -> dict[str, Any]:
        value = dict(session.to_dict())
        session_id = session.session_id
        value["links"] = self._session_links(session_id, "capture")
        return value

    def _persist_session(self, kind: str, session: ScanSession | CaptureSession) -> None:
        save_session = getattr(self.evidence, "save_session", None)
        if not callable(save_session):
            return
        payload = self._scan_payload(session) if kind == "scan" else self._capture_payload(session)
        payload["kind"] = kind
        try:
            save_session(payload)
            self.database.upsert_session(payload)
        except (OSError, TypeError, ValueError):
            pass
        except DatabaseError:
            pass

    def _handle_mqtt_command(self, topic: str, payload: str) -> None:
        """Handle only the four fixed receive-only companion command topics."""

        topics = self.publisher.topics
        try:
            value = json.loads(payload) if payload.strip() else {}
            if not isinstance(value, dict):
                raise ValidationError("MQTT command payload must be a JSON object")
            if topic == getattr(topics, "command_scan_start", None):
                self.start_scan(value)
            elif topic == getattr(topics, "command_scan_cancel", None):
                session_id = value.get("session_id")
                with self._lock:
                    session_id = session_id or self._active_id
                if not session_id:
                    raise ValidationError("no active scan to cancel")
                self.cancel_scan(str(session_id))
            elif topic == getattr(topics, "command_capture_start", None):
                self.start_capture(value)
            elif topic == getattr(topics, "command_capture_cancel", None):
                capture_id = value.get("session_id")
                with self._lock:
                    capture_id = capture_id or self._active_capture_id
                if not capture_id:
                    raise ValidationError("no active capture to cancel")
                self.cancel_capture(str(capture_id))
            else:
                return
        except (ActiveScanError, UnknownSessionError, ValidationError, ValueError) as exc:
            error_topic = getattr(topics, "command_error", None)
            if error_topic:
                self._safe_publish(error_topic, {"topic": topic, "error": str(exc)})
        except Exception:
            error_topic = getattr(topics, "command_error", None)
            if error_topic:
                self._safe_publish(error_topic, {"topic": topic, "error": "command failed"})

    def _publish_system_state(self, availability: str) -> None:
        self._safe_publish(
            self.publisher.topics.availability,
            MqttPayloads.availability(availability),
        )
        self._safe_publish(
            self.publisher.topics.capabilities,
            MqttPayloads.capabilities(self.capabilities()),
        )
        self._safe_publish(
            self.publisher.topics.health,
            MqttPayloads.health(self.health()),
        )
        publish_discovery = getattr(self.publisher, "publish_discovery", None)
        if callable(publish_discovery):
            try:
                publish_discovery()
            except Exception:
                pass

    def _publish_scan_status(self, session: ScanSession) -> None:
        self._safe_publish(
            self.publisher.topics.scan_status(session.session_id),
            MqttPayloads.scan_status(self._scan_payload(session)),
        )
        last_scan = getattr(self.publisher.topics, "last_scan", None)
        if last_scan:
            self._safe_publish(last_scan, MqttPayloads.scan_status(self._scan_payload(session)))

    def _publish_capture_status(self, session: CaptureSession) -> None:
        topic_factory = getattr(self.publisher.topics, "capture_status", None)
        if callable(topic_factory):
            self._safe_publish(topic_factory(session.session_id), self._capture_payload(session))
        last_capture = getattr(self.publisher.topics, "last_capture", None)
        if last_capture:
            self._safe_publish(last_capture, self._capture_payload(session))

    def _publish_evidence(self, record: EvidenceRecord) -> None:
        self._safe_publish(
            self.publisher.topics.scan_evidence(record.session_id),
            MqttPayloads.evidence(record),
        )

    def _safe_publish(self, topic: str, payload: Any, retain: bool = True) -> None:
        try:
            self.publisher.publish(topic, payload, retain=retain)
        except Exception:
            pass

    def _set_process_handle(self, job: _ScanJob, handle: ProcessHandle | None) -> None:
        with self._lock:
            job.process_handle = handle
            if handle is not None and job.cancel_event.is_set():
                handle.cancel()

    def _set_capture_process_handle(self, job: _CaptureJob, handle: ProcessHandle | None) -> None:
        with self._lock:
            job.process_handle = handle
            if handle is not None and job.cancel_event.is_set():
                handle.cancel()

    @staticmethod
    def _record_backend_result(backend: Any, success: bool, error: str | None = None) -> None:
        recorder = getattr(backend, "record_result", None)
        if callable(recorder):
            recorder(success, error)

    def _record_evidence(self, session_id: str, record: EvidenceRecord) -> None:
        self.evidence.append(record)
        cluster_id: str | None = None
        try:
            observation_id = self.database.add_observation(record)
            fingerprint = build_fingerprint(record)
            device_id = fingerprint.features.get("device_id")
            known = self.database.known_device(str(device_id)) if device_id else None
            target_hash = fingerprint.fingerprint_hash
            similarity = 1.0
            best_similarity = 0.0
            for candidate in self.database.list_fingerprints():
                try:
                    candidate_features = json.loads(candidate["features_json"])
                    candidate_similarity = fingerprint_similarity(fingerprint.features, candidate_features)
                except (KeyError, TypeError, json.JSONDecodeError):
                    continue
                if candidate["fingerprint_hash"] == fingerprint.fingerprint_hash:
                    target_hash = str(candidate["fingerprint_hash"])
                    similarity = 1.0
                    best_similarity = 1.0
                    break
                if candidate_similarity >= 0.70 and candidate_similarity > best_similarity:
                    target_hash = str(candidate["fingerprint_hash"])
                    similarity = candidate_similarity
                    best_similarity = candidate_similarity
            previous = self.database.get_fingerprint(target_hash)
            self.database.upsert_fingerprint(
                fingerprint.fingerprint_hash,
                fingerprint.features,
                record.observed_at,
                str(device_id) if known else None,
            )
            cluster_id = "fp-" + target_hash[:24]
            cluster_count = self.database.upsert_cluster(
                cluster_id,
                target_hash,
                similarity,
                [observation_id],
                record.observed_at,
            )
            previous_features: Mapping[str, Any] = {}
            if previous is not None:
                try:
                    previous_features = json.loads(previous["features_json"])
                except (KeyError, TypeError, json.JSONDecodeError):
                    previous_features = {}
            self.database.add_interest(
                cluster_id,
                score_interest(
                    cluster_count,
                    fingerprint.exact_identity,
                    record.data.get("rssi_dbm") if isinstance(record.data.get("rssi_dbm"), (int, float)) else None,
                    behavior_changed=behavior_changed(fingerprint.features, previous_features),
                    known_background=known is not None,
                ).to_dict(),
                record.observed_at,
            )
        except DatabaseError:
            pass
        with self._lock:
            session = self._sessions.get(session_id)
            if session is None:
                return
            session.evidence_count += 1
        self._publish_evidence(record)
        observations_topic = getattr(self.publisher.topics, "observations", None)
        if observations_topic:
            self._safe_publish(
                observations_topic,
                MqttPayloads.evidence(record),
                retain=False,
            )
        interesting_topic = getattr(self.publisher.topics, "interesting", None)
        if interesting_topic and cluster_id is not None:
            current = self.interesting_now(1)
            if current:
                self._safe_publish(
                    interesting_topic,
                    MqttPayloads.interesting({"items": current}),
                    retain=False,
                )
        cluster_topic = getattr(self.publisher.topics, "cluster", None)
        if callable(cluster_topic) and cluster_id is not None:
            cluster = self.database.get_cluster(cluster_id)
            if cluster is not None:
                try:
                    evidence_ids = [int(value) for value in json.loads(cluster["evidence_ids_json"])]
                except (KeyError, TypeError, ValueError, json.JSONDecodeError):
                    evidence_ids = []
                self._safe_publish(
                    cluster_topic(str(cluster["fingerprint_hash"])),
                    MqttPayloads.cluster({
                        "cluster_id": cluster_id,
                        "fingerprint_hash": cluster["fingerprint_hash"],
                        "evidence_count": len(evidence_ids),
                        "first_seen": cluster["first_seen"],
                        "last_seen": cluster["last_seen"],
                    }),
                )

    def _run_job(self, session_id: str, job: _ScanJob) -> None:
        try:
            session = self.get_session(session_id)
            backend = self.backends.select()
            if job.cancel_event.is_set():
                self._finish(session_id, ScanState.CANCELLED)
                return
            if backend is None:
                self._finish(
                    session_id,
                    ScanState.FAILED,
                    "No supported SDR backend is available; install rtl_433 or rtl_power",
                )
                return
            with self._lock:
                session.backend = backend.name
            result = backend.run(
                session.request,
                session_id,
                job.cancel_event,
                lambda record: self._record_evidence(session_id, record),
                on_process=lambda handle: self._set_process_handle(job, handle),
            )
            if result.cancelled or job.cancel_event.is_set():
                self._finish(session_id, ScanState.CANCELLED)
            elif result.error:
                self._record_backend_result(backend, False, result.error)
                self._finish(session_id, ScanState.FAILED, result.error)
            elif result.returncode != 0:
                error = f"{backend.name} exited with code {result.returncode}; USB SDR may be unavailable"
                self._record_backend_result(backend, False, error)
                self._finish(
                    session_id,
                    ScanState.FAILED,
                    error,
                )
            else:
                self._record_backend_result(backend, True)
                self._finish(session_id, ScanState.COMPLETED)
        except ValidationError as exc:
            self._finish(session_id, ScanState.FAILED, str(exc))
        except Exception:
            self._finish(session_id, ScanState.FAILED, "scan worker failed")

    def _run_capture(self, session_id: str, job: _CaptureJob) -> None:
        try:
            session = self.get_capture(session_id)
            selector = getattr(self.backends, "select_capture", None)
            backend = selector() if callable(selector) else None
            if job.cancel_event.is_set():
                self._finish_capture(session_id, ScanState.CANCELLED)
                return
            if backend is None:
                self._finish_capture(
                    session_id,
                    ScanState.FAILED,
                    "No RTL-SDR raw capture backend is available; install rtl-sdr",
                )
                return
            path = self.capture_path(session_id)
            path.parent.mkdir(parents=True, exist_ok=True)
            with self._lock:
                session.backend = backend.name
            result = backend.run_capture(
                session.request,
                path,
                job.cancel_event,
                on_process=lambda handle: self._set_capture_process_handle(job, handle),
            )
            session.bytes_written = path.stat().st_size if path.exists() else 0
            if session.bytes_written:
                try:
                    self.database.record_artifact(
                        path,
                        "rtl_iq_cu8",
                        session_id=session_id,
                        capture_parameters=session.to_dict(),
                        retention_class="normal",
                    )
                except DatabaseError:
                    pass
            if result.cancelled or job.cancel_event.is_set():
                self._finish_capture(session_id, ScanState.CANCELLED)
            elif result.error:
                self._record_backend_result(backend, False, result.error)
                self._finish_capture(session_id, ScanState.FAILED, result.error)
            elif result.returncode != 0:
                error = f"{backend.name} exited with code {result.returncode}; USB SDR may be unavailable"
                self._record_backend_result(backend, False, error)
                self._finish_capture(
                    session_id,
                    ScanState.FAILED,
                    error,
                )
            elif session.bytes_written == 0:
                error = "RTL-SDR returned no I/Q samples; USB SDR may be unavailable"
                self._record_backend_result(backend, False, error)
                self._finish_capture(
                    session_id,
                    ScanState.FAILED,
                    error,
                )
            else:
                self._record_backend_result(backend, True)
                self._finish_capture(session_id, ScanState.COMPLETED)
        except ValidationError as exc:
            self._finish_capture(session_id, ScanState.FAILED, str(exc))
        except Exception:
            self._finish_capture(session_id, ScanState.FAILED, "capture worker failed")

    def _finish(self, session_id: str, state: ScanState, error: str | None = None) -> None:
        with self._lock:
            session = self._sessions.get(session_id)
            if session is None or session.state is not ScanState.RUNNING:
                return
            session.finish(state, error)
            if self._active_id == session_id:
                self._active_id = None
        self.scheduler.record_observations(self.evidence.read(session_id))
        self._publish_scan_status(session)
        self._persist_session("scan", session)
        self._safe_publish(self.publisher.topics.health, MqttPayloads.health(self.health()))

    def _finish_capture(
        self, session_id: str, state: ScanState, error: str | None = None
    ) -> None:
        with self._lock:
            session = self._capture_sessions.get(session_id)
            if session is None or session.state is not ScanState.RUNNING:
                return
            session.finish(state, error)
            if self._active_capture_id == session_id:
                self._active_capture_id = None
        self._publish_capture_status(session)
        self._persist_session("capture", session)
        self._safe_publish(self.publisher.topics.health, MqttPayloads.health(self.health()))
