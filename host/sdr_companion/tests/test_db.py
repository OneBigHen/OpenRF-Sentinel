import hashlib
import json
import tempfile
import threading
import unittest
from pathlib import Path

try:
    from sdr_companion.db import ExplorerDatabase
    from sdr_companion.evidence import EvidenceRecord
except ModuleNotFoundError:
    from db import ExplorerDatabase
    from evidence import EvidenceRecord


class ExplorerDatabaseTests(unittest.TestCase):
    def test_catalog_clusters_accumulate_evidence_and_cache_non_authoritative_ai(self):
        with tempfile.TemporaryDirectory() as temporary:
            database = ExplorerDatabase(Path(temporary) / "catalog.sqlite3")
            record = EvidenceRecord(
                session_id="session-ai",
                observed_at="2026-08-11T00:00:00Z",
                source="rtl_433",
                kind="decoded",
                data={"model": "Example", "id": "abc"},
                frequency_hz=345000000,
            )
            first = database.add_observation(record)
            second = database.add_observation(record)
            database.upsert_fingerprint("fp", {"device_id": "abc"}, record.observed_at)
            database.upsert_cluster("cluster", "fp", 1.0, [first], record.observed_at)
            database.upsert_cluster("cluster", "fp", 1.0, [second], record.observed_at)
            self.assertEqual(json.loads(database.get_cluster("cluster")["evidence_ids_json"]), [first, second])
            self.assertEqual(database.activity_histogram([first, second]), [{"hour_utc": 0, "count": 2}])
            database.save_ai_explanation(
                "cache", "fp", {"authoritative": False, "summary": "manual", "evidence_ids": [first]}
            )
            self.assertFalse(database.get_ai_explanation("cache")["response"]["authoritative"])
            database.close()
    def test_schema_observation_artifact_backup_restore_and_protected_retention(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            database = ExplorerDatabase(root / "catalog.sqlite3")
            self.assertEqual(database.schema_version(), 1)
            session = {
                "session_id": "session-1",
                "kind": "scan",
                "state": "completed",
                "created_at": "2026-08-11T00:00:00Z",
            }
            database.upsert_session(session)
            record = EvidenceRecord(
                session_id="session-1",
                observed_at="2026-08-11T00:00:01Z",
                source="rtl_433",
                kind="decoded",
                data={"model": "Example", "id": "abc", "note": "raw"},
                frequency_hz=433920000,
            )
            observation_id = database.add_observation(record)
            self.assertGreater(observation_id, 0)
            self.assertEqual(
                database.list_observations()[0]["raw_json"],
                json.dumps(record.to_dict(), sort_keys=True, separators=(",", ":")),
            )

            artifact = root / "capture.cu8"
            artifact.write_bytes(b"raw-iq")
            artifact_info = database.record_artifact(
                artifact, "rtl_iq_cu8", "session-1", {"frequency_hz": 433920000}
            )
            self.assertEqual(artifact_info["sha256"], hashlib.sha256(b"raw-iq").hexdigest())

            protected = root / "protected.jsonl"
            protected.write_text("evidence", encoding="utf-8")
            database.record_artifact(protected, "fixture", "session-1", retention_class="protected")
            backup = database.backup_to(root / "backup.sqlite3")
            self.assertTrue(backup.is_file())

            restored = ExplorerDatabase(root / "restored.sqlite3")
            restored.restore_from(backup)
            self.assertEqual(len(restored.list_observations()), 1)
            self.assertEqual(len(restored.list_artifacts()), 2)
            self.assertEqual(restored.enforce_retention(max_bytes=1), 1)
            self.assertTrue(protected.is_file())
            restored.close()
            database.close()

    def test_concurrent_read_write_smoke(self):
        with tempfile.TemporaryDirectory() as temporary:
            database = ExplorerDatabase(Path(temporary) / "catalog.sqlite3")
            errors = []

            def write(index: int) -> None:
                try:
                    database.upsert_session({
                        "session_id": f"session-{index}",
                        "kind": "scan",
                        "state": "completed",
                        "created_at": "2026-08-11T00:00:00Z",
                    })
                except Exception as exc:  # pragma: no cover - failure detail
                    errors.append(exc)

            threads = [threading.Thread(target=write, args=(index,)) for index in range(8)]
            for thread in threads:
                thread.start()
            for thread in threads:
                thread.join()
            self.assertEqual(errors, [])
            self.assertEqual(database.health()["observations"], 0)
            database.close()

    def test_health_counts_external_evidence_storage(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            evidence = root / "evidence"
            evidence.mkdir()
            (evidence / "session.jsonl").write_bytes(b"evidence")
            database = ExplorerDatabase(
                root / "catalog.sqlite3", retention_bytes=1, storage_paths=(evidence,)
            )
            health = database.health()
            self.assertGreaterEqual(health["evidence_bytes"], len(b"evidence"))
            self.assertGreaterEqual(health["bytes"], health["evidence_bytes"])
            self.assertTrue(health["high_watermark"])
            database.close()


if __name__ == "__main__":
    unittest.main()
