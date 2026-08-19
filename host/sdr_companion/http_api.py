"""Small local HTTP API built only from Python's standard library."""

from __future__ import annotations

import json
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any
from urllib.parse import parse_qs, unquote, urlsplit

try:
    from .ai import AIError
    from .config import AppConfig
    from .models import ValidationError
    from .service import (
        ActiveScanError,
        CaptureNotReadyError,
        ScanService,
        StorageHighWatermarkError,
        UnknownSessionError,
    )
except ImportError:  # Support the repository's requested top-level unittest discovery.
    from ai import AIError  # type: ignore
    from config import AppConfig  # type: ignore
    from models import ValidationError  # type: ignore
    from service import (  # type: ignore
        ActiveScanError,
        CaptureNotReadyError,
        ScanService,
        StorageHighWatermarkError,
        UnknownSessionError,
    )


MAX_BODY_BYTES = 64 * 1024

_STATIC_CONTENT = {
    "/": ("index.html", "text/html; charset=utf-8"),
    "/index.html": ("index.html", "text/html; charset=utf-8"),
    "/app.js": ("app.js", "text/javascript; charset=utf-8"),
    "/style.css": ("style.css", "text/css; charset=utf-8"),
}


class _ApiServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, address: tuple[str, int], service: ScanService):
        self.service = service
        super().__init__(address, _ApiHandler)


class _ApiHandler(BaseHTTPRequestHandler):
    server: _ApiServer
    protocol_version = "HTTP/1.1"

    def log_message(self, _format: str, *_args: object) -> None:
        # Local API requests contain session identifiers and should not become noisy logs.
        return

    def do_GET(self) -> None:  # noqa: N802 - stdlib handler contract
        parsed = urlsplit(self.path)
        path = unquote(parsed.path)
        service = self.server.service
        try:
            static_file = _STATIC_CONTENT.get(path)
            if static_file is not None:
                self._static_response(*static_file)
                return
            if path == "/api/v1/capabilities":
                self._json_response(200, service.capabilities())
                return
            if path == "/api/v1/health":
                self._json_response(200, service.health())
                return
            if path == "/api/v1/discovery":
                self._json_response(200, service.discovery_status())
                return
            if path == "/api/v1/interest":
                values = parse_qs(parsed.query, keep_blank_values=True)
                self._json_response(200, {"interest": service.interesting_now(int(values.get("limit", ["50"])[0]))})
                return
            if path == "/api/v1/catalog/observations":
                values = parse_qs(parsed.query, keep_blank_values=True)
                self._json_response(200, {"observations": service.catalog_observations(int(values.get("limit", ["100"])[0]))})
                return
            if path == "/api/v1/catalog/clusters":
                values = parse_qs(parsed.query, keep_blank_values=True)
                self._json_response(200, {"clusters": service.catalog_clusters(int(values.get("limit", ["100"])[0]))})
                return
            if path == "/api/v1/catalog/activity":
                values = parse_qs(parsed.query, keep_blank_values=True)
                cluster_id = values.get("cluster_id", [None])[0]
                self._json_response(200, {"activity": service.catalog_activity(cluster_id)})
                return
            if path == "/api/v1/known-devices":
                self._json_response(200, {"known_devices": service.known_devices()})
                return
            if path == "/api/v1/sessions":
                values = parse_qs(parsed.query, keep_blank_values=True)
                raw_limit = values.get("limit", ["25"])[0]
                try:
                    limit = int(raw_limit)
                except ValueError as exc:
                    raise ValidationError("limit must be an integer") from exc
                self._json_response(200, {"sessions": service.list_sessions(limit)})
                return
            if path == "/api/v1/evidence":
                values = parse_qs(parsed.query, keep_blank_values=True)
                session_id = values.get("session_id", [""])[0]
                if not session_id:
                    self._error(400, "invalid_request", "session_id is required")
                    return
                evidence = service.get_evidence(session_id)
                self._json_response(
                    200,
                    {
                        "session_id": session_id,
                        "count": len(evidence),
                        "evidence": [record.to_dict() for record in evidence],
                    },
                )
                return
            evidence_download_id = self._evidence_download_path(path)
            if evidence_download_id is not None:
                artifact = service.evidence_path(evidence_download_id)
                if not artifact.is_file():
                    self._error(404, "not_found", "evidence file not found")
                    return
                self._file_response(
                    artifact,
                    content_type="application/jsonl; charset=utf-8",
                    disposition_name=f"{evidence_download_id}.jsonl",
                )
                return
            evidence_id = self._evidence_path(path)
            if evidence_id is not None:
                evidence = service.get_evidence(evidence_id)
                self._json_response(
                    200,
                    {
                        "session_id": evidence_id,
                        "count": len(evidence),
                        "evidence": [record.to_dict() for record in evidence],
                        "download_path": f"/api/v1/evidence/{evidence_id}/download",
                    },
                )
                return
            if path == "/api/v1/captures":
                self._error(405, "method_not_allowed", "POST is required to start a capture")
                return
            capture_data_id = self._capture_data_path(path)
            if capture_data_id is not None:
                artifact = service.capture_download_path(capture_data_id)
                if not artifact.is_file():
                    self._error(404, "not_found", "capture data not found")
                    return
                self._file_response(artifact)
                return
            session_id = self._session_path(path)
            if session_id is not None:
                session = service.get_session(session_id)
                self._json_response(200, {"session": session.to_dict()})
                return
            capture_id = self._capture_path(path)
            if capture_id is not None:
                capture = service.get_capture(capture_id)
                self._json_response(200, {"capture": capture.to_dict()})
                return
            self._error(404, "not_found", "endpoint not found")
        except CaptureNotReadyError as exc:
            self._error(409, "capture_not_ready", str(exc))
        except UnknownSessionError:
            self._error(404, "not_found", "scan session not found")
        except (TypeError, ValueError):
            self._error(400, "invalid_request", "invalid session_id")
        except Exception:
            self._error(500, "internal_error", "request could not be completed")

    def do_POST(self) -> None:  # noqa: N802 - stdlib handler contract
        path = unquote(urlsplit(self.path).path)
        service = self.server.service
        try:
            if path == "/api/v1/scans":
                payload = self._read_json_body()
                session = service.start_scan(payload)
                self._json_response(202, {"session": session.to_dict()})
                return

            if path == "/api/v1/captures":
                payload = self._read_json_body()
                capture = service.start_capture(payload)
                self._json_response(202, {"capture": capture.to_dict()})
                return

            if path == "/api/v1/discovery":
                payload = self._read_json_body()
                self._json_response(200, {"discovery": service.configure_discovery(payload)})
                return

            if path == "/api/v1/known-devices":
                payload = self._read_json_body()
                self._json_response(200, {"known_device": service.confirm_known_device(payload)})
                return

            interest_cluster_id = self._interest_explain_path(path)
            if interest_cluster_id is not None:
                self._json_response(
                    200, {"result": service.explain_interest(interest_cluster_id)}
                )
                return

            cancel_session_id = self._cancel_path(path)
            if cancel_session_id is not None:
                session = service.cancel_scan(cancel_session_id)
                self._json_response(200, {"session": session.to_dict()})
                return
            cancel_capture_id = self._capture_cancel_path(path)
            if cancel_capture_id is not None:
                capture = service.cancel_capture(cancel_capture_id)
                self._json_response(200, {"capture": capture.to_dict()})
                return
            self._error(404, "not_found", "endpoint not found")
        except ActiveScanError as exc:
            self._error(409, "active_scan", str(exc))
        except StorageHighWatermarkError as exc:
            self._error(507, "storage_high_watermark", str(exc))
        except UnknownSessionError:
            self._error(404, "not_found", "scan session not found")
        except ValidationError as exc:
            self._error(400, "invalid_request", str(exc))
        except json.JSONDecodeError:
            self._error(400, "invalid_request", "request body must be valid JSON")
        except ValueError as exc:
            self._error(400, "invalid_request", str(exc))
        except AIError:
            self._error(502, "ai_error", "AI explanation was unavailable or failed validation")
        except Exception:
            self._error(500, "internal_error", "request could not be completed")

    @staticmethod
    def _session_path(path: str) -> str | None:
        prefix = "/api/v1/scans/"
        if not path.startswith(prefix) or path.endswith("/cancel"):
            return None
        session_id = path[len(prefix) :]
        if not session_id or "/" in session_id:
            return None
        return session_id

    @staticmethod
    def _cancel_path(path: str) -> str | None:
        prefix = "/api/v1/scans/"
        suffix = "/cancel"
        if not path.startswith(prefix) or not path.endswith(suffix):
            return None
        session_id = path[len(prefix) : -len(suffix)]
        if not session_id or "/" in session_id:
            return None
        return session_id

    @staticmethod
    def _capture_path(path: str) -> str | None:
        prefix = "/api/v1/captures/"
        if not path.startswith(prefix) or path.endswith("/cancel") or path.endswith("/data"):
            return None
        session_id = path[len(prefix) :]
        if not session_id or "/" in session_id:
            return None
        return session_id

    @staticmethod
    def _capture_cancel_path(path: str) -> str | None:
        prefix = "/api/v1/captures/"
        suffix = "/cancel"
        if not path.startswith(prefix) or not path.endswith(suffix):
            return None
        session_id = path[len(prefix) : -len(suffix)]
        if not session_id or "/" in session_id:
            return None
        return session_id

    @staticmethod
    def _capture_data_path(path: str) -> str | None:
        prefix = "/api/v1/captures/"
        suffix = "/data"
        if not path.startswith(prefix) or not path.endswith(suffix):
            return None
        session_id = path[len(prefix) : -len(suffix)]
        if not session_id or "/" in session_id:
            return None
        return session_id

    @staticmethod
    def _interest_explain_path(path: str) -> str | None:
        prefix = "/api/v1/interest/"
        suffix = "/explain"
        if not path.startswith(prefix) or not path.endswith(suffix):
            return None
        cluster_id = path[len(prefix) : -len(suffix)]
        if not cluster_id or "/" in cluster_id:
            return None
        return cluster_id

    @staticmethod
    def _evidence_path(path: str) -> str | None:
        prefix = "/api/v1/evidence/"
        if not path.startswith(prefix) or path.endswith("/download"):
            return None
        session_id = path[len(prefix) :]
        if not session_id or "/" in session_id:
            return None
        return session_id

    @staticmethod
    def _evidence_download_path(path: str) -> str | None:
        prefix = "/api/v1/evidence/"
        suffix = "/download"
        if not path.startswith(prefix) or not path.endswith(suffix):
            return None
        session_id = path[len(prefix) : -len(suffix)]
        if not session_id or "/" in session_id:
            return None
        return session_id

    def _read_json_body(self) -> dict[str, Any]:
        raw_length = self.headers.get("Content-Length", "0")
        try:
            length = int(raw_length)
        except ValueError as exc:
            raise ValueError("Content-Length must be an integer") from exc
        if length < 0 or length > MAX_BODY_BYTES:
            raise ValueError("request body is too large")
        body = self.rfile.read(length)
        if not body:
            return {}
        value = json.loads(body.decode("utf-8"))
        if not isinstance(value, dict):
            raise ValidationError("request body must be a JSON object")
        return value

    def _json_response(self, status: int, payload: object) -> None:
        encoded = json.dumps(payload, sort_keys=True, separators=(",", ":"), allow_nan=False).encode(
            "utf-8"
        )
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(encoded)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(encoded)

    def _static_response(self, filename: str, content_type: str) -> None:
        from pathlib import Path

        path = Path(__file__).with_name("static") / filename
        if not path.is_file():
            self._error(404, "not_found", "static file not found")
            return
        self._file_response(path, content_type=content_type, disposition_name=None)

    def _file_response(self, path, content_type="application/octet-stream", disposition_name=None) -> None:
        size = path.stat().st_size
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(size))
        if disposition_name is not None:
            self.send_header("Content-Disposition", f'attachment; filename="{disposition_name}"')
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        with path.open("rb") as stream:
            while True:
                chunk = stream.read(64 * 1024)
                if not chunk:
                    return
                self.wfile.write(chunk)

    def _error(self, status: int, code: str, message: str) -> None:
        self._json_response(status, {"error": {"code": code, "message": message}})


def create_server(
    service: ScanService,
    host: str | None = None,
    port: int | None = None,
) -> ThreadingHTTPServer:
    """Create and start the service lifecycle, leaving serve_forever to the caller."""

    service.start()
    config: AppConfig = service.config
    return _ApiServer((host if host is not None else config.host, port if port is not None else config.port), service)
