import json
import tempfile
import threading
import time
import unittest
from pathlib import Path
from urllib.error import HTTPError
from urllib.parse import urlencode
from urllib.request import Request, urlopen

try:
    from sdr_companion.config import AppConfig
    from sdr_companion.evidence import EvidenceRecord, EvidenceStore
    from sdr_companion.http_api import create_server
    from sdr_companion.models import BackendRunResult
    from sdr_companion.service import ScanService
except ModuleNotFoundError:  # The requested unittest command uses the package as top-level.
    from config import AppConfig
    from evidence import EvidenceRecord, EvidenceStore
    from http_api import create_server
    from models import BackendRunResult
    from service import ScanService


class ImmediateBackend:
    name = "fake"

    def status(self):
        return {"available": True, "tool": "fake"}

    def run(self, request, session_id, cancel_event, on_record, on_process=None):
        on_record(
            EvidenceRecord(
                session_id=session_id,
                observed_at="2026-08-02T12:00:00Z",
                source="fake",
                kind="spectrum_sample",
                data={"power_db": -50},
                frequency_hz=433920000,
            )
        )
        return BackendRunResult(returncode=0)


class ImmediateCaptureBackend:
    name = "rtl_sdr"

    def status(self):
        return {"available": True, "tool": "rtl_sdr"}

    def run_capture(self, request, output_path, cancel_event, on_process=None):
        output_path.write_bytes(b"\x80\x80" * 8)
        return BackendRunResult(returncode=0)


class Manager:
    def select(self):
        return ImmediateBackend()

    def health(self):
        return {
            "status": "ok",
            "receive_only": True,
            "selected_backend": "fake",
            "backends": {"fake": {"available": True}},
        }

    def select_capture(self):
        return ImmediateCaptureBackend()


class HttpApiTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.config = AppConfig(data_dir=Path(self.temporary.name))
        self.service = ScanService(
            config=self.config,
            backend_manager=Manager(),
            evidence_store=EvidenceStore(self.temporary.name),
        )
        self.server = create_server(self.service, host="127.0.0.1", port=0)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.base_url = f"http://127.0.0.1:{self.server.server_address[1]}"

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.service.stop()
        self.temporary.cleanup()

    def request(self, method, path, payload=None):
        body = None if payload is None else json.dumps(payload).encode("utf-8")
        request = Request(self.base_url + path, data=body, method=method)
        if body is not None:
            request.add_header("Content-Type", "application/json")
        try:
            with urlopen(request, timeout=2) as response:
                return response.status, json.loads(response.read().decode("utf-8"))
        except HTTPError as error:
            return error.code, json.loads(error.read().decode("utf-8"))

    def request_bytes(self, method, path):
        request = Request(self.base_url + path, method=method)
        try:
            with urlopen(request, timeout=2) as response:
                return response.status, response.headers, response.read()
        except HTTPError as error:
            return error.code, error.headers, error.read()

    def test_beginner_console_and_session_links_are_available(self):
        status, headers, body = self.request_bytes("GET", "/")
        self.assertEqual(status, 200)
        self.assertIn("text/html", headers.get("Content-Type", ""))
        self.assertIn(b"OpenRF SDR Companion", body)
        self.assertIn(b"Start passive scan", body)

        status, sessions = self.request("GET", "/api/v1/sessions")
        self.assertEqual(status, 200)
        self.assertEqual(sessions["sessions"], [])

    def test_required_read_and_scan_endpoints(self):
        status, capabilities = self.request("GET", "/api/v1/capabilities")
        self.assertEqual(status, 200)
        self.assertTrue(capabilities["service"]["receive_only"])

        status, health = self.request("GET", "/api/v1/health")
        self.assertEqual(status, 200)
        self.assertEqual(health["state"], "idle")

        status, started = self.request(
            "POST",
            "/api/v1/scans",
            {"duration_seconds": 1, "frequencies_hz": [433920000]},
        )
        self.assertEqual(status, 202)
        session_id = started["session"]["session_id"]

        deadline = time.monotonic() + 2
        while time.monotonic() < deadline:
            status, scan = self.request("GET", f"/api/v1/scans/{session_id}")
            if scan["session"]["state"] == "completed":
                break
            time.sleep(0.01)
        self.assertEqual(scan["session"]["state"], "completed")

        status, evidence = self.request(
            "GET", "/api/v1/evidence?" + urlencode({"session_id": session_id})
        )
        self.assertEqual(status, 200)
        self.assertEqual(len(evidence["evidence"]), 1)

        status, sessions = self.request("GET", "/api/v1/sessions")
        self.assertEqual(status, 200)
        self.assertEqual(sessions["sessions"][0]["session_id"], session_id)
        self.assertIn("evidence", sessions["sessions"][0]["links"])

        status, headers, body = self.request_bytes(
            "GET", f"/api/v1/evidence/{session_id}/download"
        )
        self.assertEqual(status, 200)
        self.assertIn("application/jsonl", headers.get("Content-Type", ""))
        self.assertIn(session_id.encode("ascii"), body)

        status, interest = self.request("GET", "/api/v1/interest")
        self.assertEqual(status, 200)
        self.assertEqual(len(interest["interest"]), 1)
        cluster_id = interest["interest"][0]["cluster_id"]
        status, result = self.request("POST", f"/api/v1/interest/{cluster_id}/explain")
        self.assertEqual(status, 200)
        self.assertEqual(result["result"]["status"], "disabled")
        self.assertFalse(result["result"]["authoritative"])

    def test_invalid_and_unknown_requests_return_json_errors(self):
        status, value = self.request("POST", "/api/v1/scans", {"duration_seconds": 61})
        self.assertEqual(status, 400)
        self.assertEqual(value["error"]["code"], "invalid_request")

        status, value = self.request("GET", "/api/v1/scans/not-found")
        self.assertEqual(status, 404)
        self.assertEqual(value["error"]["code"], "not_found")

        status, value = self.request("POST", "/api/v1/scans/not-found/cancel")
        self.assertEqual(status, 404)
        self.assertEqual(value["error"]["code"], "not_found")

        status, value = self.request("GET", "/api/v1/evidence")
        self.assertEqual(status, 400)
        self.assertEqual(value["error"]["code"], "invalid_request")

    def test_bounded_raw_capture_has_status_and_download_endpoint(self):
        status, started = self.request(
            "POST",
            "/api/v1/captures",
            {"duration_seconds": 1, "frequency_hz": 345000000, "sample_rate_hz": 1024000},
        )
        self.assertEqual(status, 202)
        capture_id = started["capture"]["session_id"]

        deadline = time.monotonic() + 2
        while time.monotonic() < deadline:
            status, capture = self.request("GET", f"/api/v1/captures/{capture_id}")
            if capture["capture"]["state"] == "completed":
                break
            time.sleep(0.01)
        self.assertEqual(capture["capture"]["state"], "completed")
        with urlopen(self.base_url + f"/api/v1/captures/{capture_id}/data", timeout=2) as response:
            self.assertEqual(response.status, 200)
            self.assertEqual(response.read(), b"\x80\x80" * 8)

    def test_capture_download_rejects_an_incomplete_saved_session(self):
        session_id = "capture-saved"
        self.service.evidence.save_session(
            {"session_id": session_id, "kind": "capture", "state": "running"}
        )
        self.service.evidence.capture_path(session_id).write_bytes(b"\x80\x80")

        status, _headers, value = self.request_bytes(
            "GET", f"/api/v1/captures/{session_id}/data"
        )
        self.assertEqual(status, 409)
        self.assertIn(b"capture_not_ready", value)


if __name__ == "__main__":
    unittest.main()
