"""Durable Explorer catalog backed only by the Python standard library."""

from __future__ import annotations

import hashlib
import json
import sqlite3
import threading
from contextlib import contextmanager
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Iterator, Mapping

try:
    from .evidence import EvidenceRecord
except ImportError:  # Support top-level unittest discovery.
    from evidence import EvidenceRecord  # type: ignore


SCHEMA_VERSION = 1
_MIGRATION_DIR = Path(__file__).with_name("migrations")


def _utc_now() -> str:
    return datetime.now(timezone.utc).replace(microsecond=0).isoformat().replace("+00:00", "Z")


def _path_bytes(path: Path) -> int:
    if path.is_file():
        try:
            return path.stat().st_size
        except OSError:
            return 0
    if not path.is_dir():
        return 0
    total = 0
    try:
        for child in path.rglob("*"):
            if child.is_file():
                try:
                    total += child.stat().st_size
                except OSError:
                    continue
    except OSError:
        return total
    return total


class DatabaseError(RuntimeError):
    """Raised when catalog state cannot be read or written safely."""


class ExplorerDatabase:
    """Small transactional catalog; raw evidence is stored, never rewritten."""

    def __init__(
        self,
        path: str | Path,
        retention_bytes: int = 512 * 1024 * 1024,
        storage_paths: tuple[str | Path, ...] = (),
    ):
        self.path = Path(path)
        self.retention_bytes = retention_bytes
        self.storage_paths = tuple(Path(value) for value in storage_paths)
        self.path.parent.mkdir(parents=True, exist_ok=True)
        self._lock = threading.RLock()
        try:
            self._connection = sqlite3.connect(
                self.path, timeout=5.0, isolation_level=None, check_same_thread=False
            )
            self._connection.row_factory = sqlite3.Row
            self._initialize()
        except sqlite3.Error as exc:
            raise DatabaseError("could not initialize Explorer catalog") from exc

    def close(self) -> None:
        with self._lock:
            self._connection.close()

    def _initialize(self) -> None:
        with self._lock:
            connection = self._connection
            connection.execute("PRAGMA journal_mode=WAL")
            connection.execute("PRAGMA synchronous=NORMAL")
            connection.execute("PRAGMA foreign_keys=ON")
            connection.execute("PRAGMA busy_timeout=5000")
            connection.execute(
                "CREATE TABLE IF NOT EXISTS schema_version "
                "(version INTEGER NOT NULL)"
            )
            current = connection.execute(
                "SELECT version FROM schema_version ORDER BY version DESC LIMIT 1"
            ).fetchone()
            version = int(current[0]) if current else 0
            if version > SCHEMA_VERSION:
                raise DatabaseError("catalog schema is newer than this Explorer")
            for next_version in range(version + 1, SCHEMA_VERSION + 1):
                sql = (_MIGRATION_DIR / f"{next_version:03d}_initial.sql").read_text(
                    encoding="utf-8"
                )
                try:
                    connection.execute("BEGIN IMMEDIATE")
                    connection.executescript(sql)
                    connection.execute("DELETE FROM schema_version")
                    connection.execute(
                        "INSERT INTO schema_version(version) VALUES (?)", (next_version,)
                    )
                    connection.commit()
                except (OSError, sqlite3.Error):
                    connection.rollback()
                    raise

    @contextmanager
    def _transaction(self) -> Iterator[sqlite3.Connection]:
        with self._lock:
            try:
                self._connection.execute("BEGIN IMMEDIATE")
                yield self._connection
                self._connection.commit()
            except sqlite3.Error as exc:
                self._connection.rollback()
                raise DatabaseError("catalog transaction failed") from exc

    def schema_version(self) -> int:
        with self._lock:
            row = self._connection.execute(
                "SELECT version FROM schema_version ORDER BY version DESC LIMIT 1"
            ).fetchone()
            return int(row[0]) if row else 0

    def upsert_session(self, value: Mapping[str, Any]) -> None:
        session_id = str(value["session_id"])
        metadata = json.dumps(dict(value), sort_keys=True, separators=(",", ":"), allow_nan=False)
        with self._transaction() as connection:
            connection.execute(
                """INSERT INTO sessions
                   (session_id, kind, state, created_at, started_at, finished_at,
                    backend, error, metadata_json)
                   VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
                   ON CONFLICT(session_id) DO UPDATE SET
                    kind=excluded.kind, state=excluded.state,
                    started_at=excluded.started_at, finished_at=excluded.finished_at,
                    backend=excluded.backend, error=excluded.error,
                    metadata_json=excluded.metadata_json""",
                (
                    session_id,
                    str(value.get("kind", "scan")),
                    str(value.get("state", "unknown")),
                    str(value.get("created_at", _utc_now())),
                    value.get("started_at"),
                    value.get("finished_at"),
                    value.get("backend"),
                    value.get("error"),
                    metadata,
                ),
            )

    def add_observation(self, record: EvidenceRecord) -> int:
        raw = json.dumps(record.to_dict(), sort_keys=True, separators=(",", ":"), allow_nan=False)
        payload = dict(record.data)
        decoder = payload.get("model") or payload.get("protocol") or payload.get("decoder")
        device_id = payload.get("id") or payload.get("device_id") or payload.get("serial")
        normalized = {
            "frequency_hz": record.frequency_hz,
            "decoder": str(decoder) if decoder is not None else None,
            "device_id": str(device_id) if device_id is not None else None,
            "source": record.source,
            "kind": record.kind,
        }
        with self._transaction() as connection:
            # A session may be absent when a database is attached to an older
            # JSONL export; preserve the observation while keeping the FK honest.
            connection.execute(
                """INSERT OR IGNORE INTO sessions
                   (session_id, kind, state, created_at, metadata_json)
                   VALUES (?, 'scan', 'imported', ?, '{}')""",
                (record.session_id, record.observed_at),
            )
            cursor = connection.execute(
                """INSERT INTO observations
                   (session_id, observed_at, source, kind, frequency_hz, decoder,
                    device_id, raw_json, normalized_json, created_at)
                   VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)""",
                (
                    record.session_id,
                    record.observed_at,
                    record.source,
                    record.kind,
                    record.frequency_hz,
                    normalized["decoder"],
                    normalized["device_id"],
                    raw,
                    json.dumps(normalized, sort_keys=True, separators=(",", ":")),
                    _utc_now(),
                ),
            )
            return int(cursor.lastrowid)

    def record_artifact(
        self,
        path: str | Path,
        artifact_type: str,
        session_id: str | None = None,
        capture_parameters: Mapping[str, Any] | None = None,
        retention_class: str = "normal",
    ) -> dict[str, Any]:
        artifact_path = Path(path)
        if not artifact_path.is_file():
            raise DatabaseError("artifact does not exist")
        digest = hashlib.sha256()
        size = 0
        with artifact_path.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
                size += len(chunk)
        artifact_id = digest.hexdigest()
        value = {
            "artifact_id": artifact_id,
            "session_id": session_id,
            "path": str(artifact_path),
            "artifact_type": artifact_type,
            "size_bytes": size,
            "sha256": artifact_id,
            "capture_parameters": dict(capture_parameters or {}),
            "retention_class": retention_class,
            "created_at": _utc_now(),
        }
        with self._transaction() as connection:
            connection.execute(
                """INSERT INTO evidence_artifacts
                   (artifact_id, session_id, path, artifact_type, size_bytes, sha256,
                    capture_parameters_json, retention_class, created_at)
                   VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
                   ON CONFLICT(path) DO UPDATE SET
                    artifact_id=excluded.artifact_id, session_id=excluded.session_id,
                    artifact_type=excluded.artifact_type, size_bytes=excluded.size_bytes,
                    sha256=excluded.sha256,
                    capture_parameters_json=excluded.capture_parameters_json,
                    retention_class=excluded.retention_class""",
                (
                    value["artifact_id"], value["session_id"], value["path"],
                    value["artifact_type"], value["size_bytes"], value["sha256"],
                    json.dumps(value["capture_parameters"], sort_keys=True, separators=(",", ":")),
                    value["retention_class"], value["created_at"],
                ),
            )
        return value

    def list_observations(self, limit: int = 100) -> list[dict[str, Any]]:
        limit = max(1, min(int(limit), 1000))
        with self._lock:
            rows = self._connection.execute(
                "SELECT * FROM observations ORDER BY observation_id DESC LIMIT ?", (limit,)
            ).fetchall()
        return [dict(row) for row in rows]

    def list_artifacts(self) -> list[dict[str, Any]]:
        with self._lock:
            rows = self._connection.execute(
                "SELECT * FROM evidence_artifacts ORDER BY created_at DESC"
            ).fetchall()
        return [dict(row) for row in rows]

    def get_fingerprint(self, fingerprint_hash: str) -> dict[str, Any] | None:
        with self._lock:
            row = self._connection.execute(
                "SELECT * FROM fingerprints WHERE fingerprint_hash = ?", (fingerprint_hash,)
            ).fetchone()
        return dict(row) if row else None

    def list_fingerprints(self, limit: int = 1000) -> list[dict[str, Any]]:
        limit = max(1, min(int(limit), 5000))
        with self._lock:
            rows = self._connection.execute(
                "SELECT * FROM fingerprints ORDER BY last_seen DESC LIMIT ?", (limit,)
            ).fetchall()
        return [dict(row) for row in rows]

    def upsert_fingerprint(
        self, fingerprint_hash: str, features: Mapping[str, Any], observed_at: str,
        known_device_id: str | None = None,
    ) -> int:
        encoded = json.dumps(dict(features), sort_keys=True, separators=(",", ":"), allow_nan=False)
        with self._transaction() as connection:
            row = connection.execute(
                "SELECT observation_count, first_seen FROM fingerprints WHERE fingerprint_hash = ?",
                (fingerprint_hash,),
            ).fetchone()
            count = int(row[0]) + 1 if row else 1
            first_seen = str(row[1]) if row else observed_at
            connection.execute(
                """INSERT INTO fingerprints
                   (fingerprint_hash, features_json, first_seen, last_seen, observation_count, known_device_id)
                   VALUES (?, ?, ?, ?, ?, ?)
                   ON CONFLICT(fingerprint_hash) DO UPDATE SET
                    features_json=excluded.features_json, last_seen=excluded.last_seen,
                    observation_count=excluded.observation_count,
                    known_device_id=COALESCE(excluded.known_device_id, fingerprints.known_device_id)""",
                (fingerprint_hash, encoded, first_seen, observed_at, count, known_device_id),
            )
            return count

    def confirm_known_device(
        self, device_id: str, label: str, identity: Mapping[str, Any],
        expected_behavior: str | None = None,
    ) -> None:
        with self._transaction() as connection:
            connection.execute(
                """INSERT INTO known_devices
                   (device_id, label, identity_json, expected_behavior, confirmed_at)
                   VALUES (?, ?, ?, ?, ?)
                   ON CONFLICT(device_id) DO UPDATE SET
                    label=excluded.label, identity_json=excluded.identity_json,
                    expected_behavior=excluded.expected_behavior, confirmed_at=excluded.confirmed_at""",
                (device_id, label, json.dumps(dict(identity), sort_keys=True, separators=(",", ":")),
                 expected_behavior, _utc_now()),
            )

    def known_device(self, device_id: str) -> dict[str, Any] | None:
        with self._lock:
            row = self._connection.execute(
                "SELECT * FROM known_devices WHERE device_id = ?", (device_id,)
            ).fetchone()
        return dict(row) if row else None

    def upsert_cluster(
        self, cluster_id: str, fingerprint_hash: str, similarity: float,
        evidence_ids: list[int], observed_at: str,
    ) -> int:
        with self._transaction() as connection:
            existing = connection.execute(
                "SELECT evidence_ids_json FROM clusters WHERE cluster_id = ?", (cluster_id,)
            ).fetchone()
            if existing:
                try:
                    old_ids = json.loads(existing[0])
                except (TypeError, json.JSONDecodeError):
                    old_ids = []
                evidence_ids = list(dict.fromkeys([int(item) for item in old_ids] + evidence_ids))
            connection.execute(
                """INSERT INTO clusters
                   (cluster_id, fingerprint_hash, similarity, evidence_ids_json, first_seen, last_seen)
                   VALUES (?, ?, ?, ?, ?, ?)
                   ON CONFLICT(cluster_id) DO UPDATE SET
                    similarity=excluded.similarity, evidence_ids_json=excluded.evidence_ids_json,
                    last_seen=excluded.last_seen""",
                (cluster_id, fingerprint_hash, similarity,
                 json.dumps(evidence_ids, separators=(",", ":")), observed_at, observed_at),
            )
            return len(evidence_ids)

    def get_cluster(self, cluster_id: str) -> dict[str, Any] | None:
        with self._lock:
            row = self._connection.execute(
                "SELECT * FROM clusters WHERE cluster_id = ?", (cluster_id,)
            ).fetchone()
        return dict(row) if row else None

    def list_clusters(self, limit: int = 100) -> list[dict[str, Any]]:
        limit = max(1, min(int(limit), 500))
        with self._lock:
            rows = self._connection.execute(
                "SELECT * FROM clusters ORDER BY last_seen DESC LIMIT ?", (limit,)
            ).fetchall()
        return [dict(row) for row in rows]

    def activity_histogram(self, observation_ids: list[int] | None = None) -> list[dict[str, int]]:
        with self._lock:
            if observation_ids is not None:
                values = [int(value) for value in observation_ids]
                if not values:
                    return []
                placeholders = ",".join("?" for _ in values)
                rows = self._connection.execute(
                    f"SELECT observed_at FROM observations WHERE observation_id IN ({placeholders})",
                    values,
                ).fetchall()
            else:
                rows = self._connection.execute("SELECT observed_at FROM observations").fetchall()
        counts: dict[int, int] = {}
        for row in rows:
            try:
                hour = datetime.fromisoformat(str(row[0]).replace("Z", "+00:00")).hour
            except (TypeError, ValueError):
                continue
            counts[hour] = counts.get(hour, 0) + 1
        return [{"hour_utc": hour, "count": counts[hour]} for hour in sorted(counts)]

    def get_observations(self, observation_ids: list[int]) -> list[dict[str, Any]]:
        ids = [int(item) for item in observation_ids]
        if not ids:
            return []
        placeholders = ",".join("?" for _ in ids)
        with self._lock:
            rows = self._connection.execute(
                f"SELECT * FROM observations WHERE observation_id IN ({placeholders}) ORDER BY observation_id",
                ids,
            ).fetchall()
        return [dict(row) for row in rows]

    def get_ai_explanation(self, cache_key: str) -> dict[str, Any] | None:
        with self._lock:
            row = self._connection.execute(
                "SELECT * FROM ai_explanations WHERE cache_key = ?", (cache_key,)
            ).fetchone()
        if not row:
            return None
        value = dict(row)
        try:
            value["response"] = json.loads(value.pop("response_json"))
        except (TypeError, json.JSONDecodeError) as exc:
            raise DatabaseError("cached AI explanation is malformed") from exc
        return value

    def save_ai_explanation(
        self, cache_key: str, fingerprint_hash: str, response: Mapping[str, Any],
    ) -> None:
        if response.get("authoritative") is not False:
            raise DatabaseError("AI explanation must remain non-authoritative")
        encoded = json.dumps(dict(response), sort_keys=True, separators=(",", ":"), allow_nan=False)
        with self._transaction() as connection:
            connection.execute(
                """INSERT INTO ai_explanations
                   (cache_key, fingerprint_hash, response_json, authoritative, created_at)
                   VALUES (?, ?, ?, 0, ?)
                   ON CONFLICT(cache_key) DO UPDATE SET
                    fingerprint_hash=excluded.fingerprint_hash,
                    response_json=excluded.response_json, authoritative=0,
                    created_at=excluded.created_at""",
                (cache_key, fingerprint_hash, encoded, _utc_now()),
            )

    def add_interest(
        self, cluster_id: str, result: Mapping[str, Any], created_at: str | None = None,
    ) -> int:
        with self._transaction() as connection:
            cursor = connection.execute(
                """INSERT INTO interest_events
                   (cluster_id, score, components_json, reasons_json, created_at)
                   VALUES (?, ?, ?, ?, ?)""",
                (cluster_id, float(result["score"]),
                 json.dumps(result["components"], sort_keys=True, separators=(",", ":")),
                 json.dumps(result["reasons"], sort_keys=True, separators=(",", ":")),
                 created_at or _utc_now()),
            )
            return int(cursor.lastrowid)

    def list_interest(self, limit: int = 50) -> list[dict[str, Any]]:
        limit = max(1, min(int(limit), 500))
        with self._lock:
            rows = self._connection.execute(
                "SELECT * FROM interest_events ORDER BY score DESC, created_at DESC LIMIT ?",
                (limit,),
            ).fetchall()
        return [dict(row) for row in rows]

    def list_known_devices(self) -> list[dict[str, Any]]:
        with self._lock:
            rows = self._connection.execute(
                "SELECT * FROM known_devices ORDER BY label, device_id"
            ).fetchall()
        return [dict(row) for row in rows]

    def health(self) -> dict[str, Any]:
        database_paths = (self.path, Path(f"{self.path}-wal"), Path(f"{self.path}-shm"))
        database_bytes = sum(_path_bytes(path) for path in database_paths)
        evidence_bytes = sum(_path_bytes(path) for path in self.storage_paths)
        storage_bytes = database_bytes + evidence_bytes
        with self._lock:
            observations = int(self._connection.execute("SELECT COUNT(*) FROM observations").fetchone()[0])
            artifacts = int(self._connection.execute("SELECT COUNT(*) FROM evidence_artifacts").fetchone()[0])
        high_watermark = storage_bytes >= self.retention_bytes
        return {
            "status": "degraded" if high_watermark else "ok",
            "schema_version": self.schema_version(),
            "path": str(self.path),
            "bytes": storage_bytes,
            "database_bytes": database_bytes,
            "evidence_bytes": evidence_bytes,
            "storage_paths": [str(path) for path in self.storage_paths],
            "retention_bytes": self.retention_bytes,
            "high_watermark": high_watermark,
            "observations": observations,
            "artifacts": artifacts,
        }

    def enforce_retention(self, max_bytes: int | None = None) -> int:
        """Remove oldest normal artifacts only; protected evidence is immutable."""

        limit = max_bytes or self.retention_bytes
        removed = 0
        while self.health()["bytes"] > limit:
            with self._transaction() as connection:
                row = connection.execute(
                    """SELECT artifact_id, path FROM evidence_artifacts
                       WHERE retention_class NOT IN ('protected', 'permanent')
                       ORDER BY created_at ASC LIMIT 1"""
                ).fetchone()
                if row is None:
                    break
                connection.execute("DELETE FROM evidence_artifacts WHERE artifact_id = ?", (row[0],))
            try:
                Path(row[1]).unlink(missing_ok=True)
            except OSError:
                pass
            removed += 1
        return removed

    def backup_to(self, destination: str | Path) -> Path:
        target = Path(destination)
        target.parent.mkdir(parents=True, exist_ok=True)
        with self._lock:
            backup = sqlite3.connect(target)
            try:
                self._connection.backup(backup)
            finally:
                backup.close()
        return target

    def restore_from(self, source: str | Path) -> None:
        source_path = Path(source)
        if not source_path.is_file():
            raise DatabaseError("backup does not exist")
        with self._lock:
            source_connection = sqlite3.connect(source_path)
            source_connection.row_factory = sqlite3.Row
            try:
                source_connection.backup(self._connection)
            except sqlite3.Error as exc:
                raise DatabaseError("catalog restore failed") from exc
            finally:
                source_connection.close()
