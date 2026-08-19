import tempfile
import threading
import time
import unittest
import json
from pathlib import Path

try:
    from sdr_companion.config import AppConfig
    from sdr_companion.db import ExplorerDatabase
    from sdr_companion.evidence import EvidenceRecord, EvidenceStore
    from sdr_companion.models import BackendRunResult, ScanState
    from sdr_companion.service import ActiveScanError, ScanService, StorageHighWatermarkError
except ModuleNotFoundError:  # The requested unittest command uses the package as top-level.
    from config import AppConfig
    from db import ExplorerDatabase
    from evidence import EvidenceRecord, EvidenceStore
    from models import BackendRunResult, ScanState
    from service import ActiveScanError, ScanService, StorageHighWatermarkError


class FakePublisher:
    def __init__(self):
        self.messages = []
        self.topics = type(
            "Topics",
            (),
            {
                "availability": "test/availability",
                "health": "test/health",
                "capabilities": "test/capabilities",
                "observations": "test/observations",
                "interesting": "test/interesting",
                "scan_status": lambda _self, session_id: f"test/scans/{session_id}/status",
                "scan_evidence": lambda _self, session_id: f"test/scans/{session_id}/evidence",
                "cluster": lambda _self, fingerprint: f"test/clusters/{fingerprint}",
            },
        )()

    def health(self):
        return {"status": "disabled", "enabled": False, "publisher_available": False}

    def publish(self, topic, payload, retain=True):
        self.messages.append((topic, payload, retain))
        return True

    def publish_discovery(self):
        return 0


class FakeBackend:
    name = "fake"

    def __init__(self, blocking=False):
        self.blocking = blocking
        self.started = threading.Event()

    def status(self):
        return {"available": True, "tool": "fake"}

    def run(self, request, session_id, cancel_event, on_record, on_process=None):
        self.started.set()
        if self.blocking:
            while not cancel_event.wait(0.01):
                pass
            return BackendRunResult(returncode=-15, cancelled=True)
        on_record(
            EvidenceRecord(
                session_id=session_id,
                observed_at="2026-08-02T12:00:00Z",
                source="fake",
                kind="spectrum_sample",
                data={"power_db": -44},
                frequency_hz=433920000,
            )
        )
        return BackendRunResult(returncode=0)


class FakeManager:
    def __init__(self, backend=None):
        self.backend = backend

    def select(self):
        return self.backend

    def health(self):
        if self.backend is None:
            return {
                "status": "degraded",
                "reason": "No supported SDR backend is available",
                "selected_backend": None,
                "backends": {},
                "receive_only": True,
            }
        return {
            "status": "ok",
            "selected_backend": self.backend.name,
            "backends": {"fake": self.backend.status()},
            "receive_only": True,
        }


def wait_for_terminal(service, session_id):
    deadline = time.monotonic() + 3
    while time.monotonic() < deadline:
        session = service.get_session(session_id)
        if session.state in {ScanState.COMPLETED, ScanState.CANCELLED, ScanState.FAILED}:
            return session
        time.sleep(0.01)
    raise AssertionError("scan did not reach a terminal state")


class ScanServiceTests(unittest.TestCase):
    def make_service(self, manager):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        config = AppConfig(data_dir=Path(temporary.name))
        publisher = FakePublisher()
        service = ScanService(
            config=config,
            backend_manager=manager,
            evidence_store=EvidenceStore(temporary.name),
            publisher=publisher,
        )
        service.start()
        self.addCleanup(service.stop)
        return service, publisher

    def test_completed_scan_persists_evidence_and_publishes_status(self):
        service, publisher = self.make_service(FakeManager(FakeBackend()))

        started = service.start_scan({"duration_seconds": 1, "frequencies_hz": [433920000]})
        session = wait_for_terminal(service, started.session_id)

        self.assertEqual(session.state, ScanState.COMPLETED)
        self.assertEqual(session.evidence_count, 1)
        self.assertEqual(service.get_evidence(session.session_id)[0].source, "fake")
        topics = [message[0] for message in publisher.messages]
        self.assertIn(f"test/scans/{session.session_id}/status", topics)
        self.assertIn(f"test/scans/{session.session_id}/evidence", topics)
        self.assertIn("test/observations", topics)
        self.assertIn("test/interesting", topics)
        self.assertTrue(any(topic.startswith("test/clusters/") for topic in topics))

    def test_only_one_scan_can_run_and_cancel_reaches_cancelled(self):
        backend = FakeBackend(blocking=True)
        service, _publisher = self.make_service(FakeManager(backend))

        first = service.start_scan({"duration_seconds": 2})
        self.assertTrue(backend.started.wait(1))
        with self.assertRaises(ActiveScanError):
            service.start_scan({"duration_seconds": 1})

        service.cancel_scan(first.session_id)
        session = wait_for_terminal(service, first.session_id)
        self.assertEqual(session.state, ScanState.CANCELLED)
        self.assertEqual(service.health()["state"], "idle")

    def test_missing_backend_fails_a_session_without_crashing_the_service(self):
        service, _publisher = self.make_service(FakeManager())

        started = service.start_scan({})
        session = wait_for_terminal(service, started.session_id)

        self.assertEqual(session.state, ScanState.FAILED)
        self.assertIn("No supported SDR backend", session.error)
        self.assertEqual(service.health()["status"], "degraded")

    def test_saved_capture_artifact_remains_reachable_after_service_reload(self):
        with tempfile.TemporaryDirectory() as temporary:
            store = EvidenceStore(temporary)
            session_id = "capture-reloaded"
            store.save_session(
                {
                    "session_id": session_id,
                    "kind": "capture",
                    "state": "completed",
                }
            )
            artifact = store.capture_path(session_id)
            artifact.write_bytes(b"\x80\x80")

            reloaded = ScanService(
                config=AppConfig(data_dir=Path(temporary)),
                backend_manager=FakeManager(),
                evidence_store=store,
                publisher=FakePublisher(),
            )
            self.addCleanup(reloaded.stop)

            self.assertEqual(reloaded.capture_download_path(session_id), artifact)

    def test_capture_is_blocked_before_storage_high_watermark(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            store = EvidenceStore(root)
            (store.capture_dir / "existing.cu8").write_bytes(b"full")
            database = ExplorerDatabase(
                root / "catalog.sqlite3", retention_bytes=1, storage_paths=(store.capture_dir,)
            )
            service = ScanService(
                config=AppConfig(data_dir=root),
                backend_manager=FakeManager(),
                evidence_store=store,
                database=database,
                publisher=FakePublisher(),
            )
            self.addCleanup(service.stop)
            with self.assertRaises(StorageHighWatermarkError):
                service.start_capture({"frequency_hz": 433920000})
            database.close()

    def test_similar_unknown_observations_share_a_cluster(self):
        class SimilarBackend(FakeBackend):
            def run(self, request, session_id, cancel_event, on_record, on_process=None):
                for duration in (100, 200):
                    on_record(
                        EvidenceRecord(
                            session_id=session_id,
                            observed_at="2026-08-02T12:00:00Z",
                            source="fake",
                            kind="decoded",
                            data={"model": "unknown", "pulse_us": 136, "duration_us": duration},
                            frequency_hz=433920000,
                        )
                    )
                return BackendRunResult(returncode=0)

        service, _publisher = self.make_service(FakeManager(SimilarBackend()))
        session = wait_for_terminal(
            service, service.start_scan({"duration_seconds": 1, "frequencies_hz": [433920000]}).session_id
        )
        self.assertEqual(session.state, ScanState.COMPLETED)
        clusters = []
        for fingerprint in service.database.list_fingerprints():
            cluster = service.database.get_cluster("fp-" + fingerprint["fingerprint_hash"][:24])
            if cluster is not None:
                clusters.append(cluster)
        self.assertEqual(len(clusters), 1)
        self.assertEqual(len(json.loads(clusters[0]["evidence_ids_json"])), 2)


if __name__ == "__main__":
    unittest.main()
