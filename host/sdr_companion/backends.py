"""Receive-only subprocess backends with fixed arguments and group cancellation."""

from __future__ import annotations

import os
import queue
import shutil
import signal
import subprocess
import threading
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Callable

try:
    from .config import AppConfig
    from .evidence import EvidenceRecord, parse_rtl_433_line, parse_rtl_power_line
    from .models import BackendRunResult, CaptureRequest, MAX_CAPTURE_BYTES, ScanRequest
except ImportError:  # Support the repository's requested top-level unittest discovery.
    from config import AppConfig  # type: ignore
    from evidence import EvidenceRecord, parse_rtl_433_line, parse_rtl_power_line  # type: ignore
    from models import BackendRunResult, CaptureRequest, MAX_CAPTURE_BYTES, ScanRequest  # type: ignore


RecordCallback = Callable[[EvidenceRecord], None]
ProcessCallback = Callable[["ProcessHandle | None"], None]


class ProcessHandle:
    """Own a subprocess group so cancellation cannot leave child tools behind."""

    def __init__(self, process: subprocess.Popen[str]):
        self.process = process
        self._lock = threading.Lock()
        self._cancelled = False

    def cancel(self) -> None:
        with self._lock:
            if self._cancelled:
                return
            self._cancelled = True
            process = self.process
            if process.poll() is not None:
                return
            if os.name == "nt":
                try:
                    process.send_signal(signal.CTRL_BREAK_EVENT)
                except (AttributeError, OSError):
                    process.terminate()
            else:
                try:
                    os.killpg(os.getpgid(process.pid), signal.SIGTERM)
                except (ProcessLookupError, PermissionError, OSError):
                    process.terminate()
            try:
                process.wait(timeout=0.75)
            except subprocess.TimeoutExpired:
                if os.name == "nt":
                    process.kill()
                else:
                    try:
                        os.killpg(os.getpgid(process.pid), signal.SIGKILL)
                    except (ProcessLookupError, PermissionError, OSError):
                        process.kill()


class SubprocessRunner:
    """Stream stdout while enforcing a watchdog around the tool's own timeout."""

    def run(
        self,
        command: list[str],
        duration_seconds: int,
        cancel_event: threading.Event,
        on_line: Callable[[str], None],
        on_process: ProcessCallback | None = None,
    ) -> BackendRunResult:
        popen_kwargs: dict[str, object] = {
            "shell": False,
            "stdout": subprocess.PIPE,
            "stderr": subprocess.PIPE,
            "text": True,
            "bufsize": 1,
        }
        if os.name == "nt":
            popen_kwargs["creationflags"] = subprocess.CREATE_NEW_PROCESS_GROUP
        else:
            popen_kwargs["start_new_session"] = True
        try:
            process = subprocess.Popen(command, **popen_kwargs)  # type: ignore[arg-type]
        except FileNotFoundError:
            return BackendRunResult(error="SDR tool was not found")
        except OSError:
            return BackendRunResult(error="SDR tool could not be started")

        handle = ProcessHandle(process)
        if on_process is not None:
            on_process(handle)
        lines: queue.Queue[str | None] = queue.Queue()
        stderr_done = threading.Event()

        def drain_stdout() -> None:
            assert process.stdout is not None
            try:
                for line in iter(process.stdout.readline, ""):
                    lines.put(line)
            finally:
                lines.put(None)

        def drain_stderr() -> None:
            assert process.stderr is not None
            try:
                for _line in iter(process.stderr.readline, ""):
                    pass
            finally:
                stderr_done.set()

        stdout_thread = threading.Thread(target=drain_stdout, name="sdr-stdout", daemon=True)
        stderr_thread = threading.Thread(target=drain_stderr, name="sdr-stderr", daemon=True)
        stdout_thread.start()
        stderr_thread.start()
        deadline = time.monotonic() + duration_seconds + 2.0
        stdout_done = False
        cancelled = False
        timed_out = False
        try:
            while True:
                if cancel_event.is_set() and not cancelled:
                    cancelled = True
                    handle.cancel()
                elif time.monotonic() >= deadline and process.poll() is None:
                    timed_out = True
                    handle.cancel()

                try:
                    line = lines.get(timeout=0.05)
                except queue.Empty:
                    line = ""
                if line is None:
                    stdout_done = True
                elif line:
                    on_line(line.rstrip("\r\n"))

                if process.poll() is not None and stdout_done and stderr_done.is_set() and lines.empty():
                    break
        finally:
            if process.poll() is None:
                handle.cancel()
            stdout_thread.join(timeout=1.0)
            stderr_thread.join(timeout=1.0)
            if on_process is not None:
                on_process(None)

        return BackendRunResult(
            returncode=process.poll(),
            cancelled=cancelled or cancel_event.is_set(),
            timed_out=timed_out,
            error=("SDR tool exceeded the bounded scan window" if timed_out else None),
        )

    def run_capture(
        self,
        command: list[str],
        duration_seconds: int,
        cancel_event: threading.Event,
        on_process: ProcessCallback | None = None,
    ) -> BackendRunResult:
        """Run a fixed raw-capture command without decoding binary stdout."""

        popen_kwargs: dict[str, object] = {
            "shell": False,
            "stdout": subprocess.DEVNULL,
            "stderr": subprocess.PIPE,
            "text": True,
        }
        if os.name == "nt":
            popen_kwargs["creationflags"] = subprocess.CREATE_NEW_PROCESS_GROUP
        else:
            popen_kwargs["start_new_session"] = True
        try:
            process = subprocess.Popen(command, **popen_kwargs)  # type: ignore[arg-type]
        except FileNotFoundError:
            return BackendRunResult(error="RTL-SDR capture tool was not found")
        except OSError:
            return BackendRunResult(error="RTL-SDR capture tool could not be started")

        handle = ProcessHandle(process)
        if on_process is not None:
            on_process(handle)
        cancelled = False
        timed_out = False
        deadline = time.monotonic() + duration_seconds + 2.0
        try:
            while process.poll() is None:
                if cancel_event.is_set() and not cancelled:
                    cancelled = True
                    handle.cancel()
                    break
                if time.monotonic() >= deadline:
                    timed_out = True
                    handle.cancel()
                    break
                time.sleep(0.05)
            returncode = process.poll()
        finally:
            if process.poll() is None:
                handle.cancel()
            if on_process is not None:
                on_process(None)

        return BackendRunResult(
            returncode=returncode,
            cancelled=cancelled or cancel_event.is_set(),
            timed_out=timed_out,
            error=("RTL-SDR capture exceeded the bounded window" if timed_out else None),
        )


class SubprocessBackend:
    name = "sdr"

    def __init__(self, executable: str, runner: SubprocessRunner | None = None):
        self.executable = executable
        self.runner = runner or SubprocessRunner()
        self._resolved = shutil.which(executable) if executable else None
        self._state_lock = threading.Lock()
        self._hardware_verified: bool | None = None
        self._last_error: str | None = None
        self._last_result_at: str | None = None

    def record_result(self, success: bool, error: str | None = None) -> None:
        """Record hardware evidence from an actual bounded tool run."""

        with self._state_lock:
            self._hardware_verified = bool(success)
            self._last_error = None if success else (error or "SDR run failed")
            self._last_result_at = datetime.now(timezone.utc).replace(
                microsecond=0
            ).isoformat().replace("+00:00", "Z")

    def _hardware_status(self) -> dict[str, object]:
        with self._state_lock:
            verified = self._hardware_verified
            last_error = self._last_error
            last_result_at = self._last_result_at
        if verified is True:
            reason = "USB SDR hardware verified by the last successful run"
        elif verified is False:
            reason = f"last SDR run failed: {last_error or 'hardware unavailable'}"
        else:
            reason = "executable found; USB SDR hardware has not been verified"
        return {
            "hardware_verified": verified,
            "last_error": last_error,
            "last_result_at": last_result_at,
            "reason": reason,
        }

    def status(self) -> dict[str, object]:
        if self._resolved:
            value = {
                "available": True,
                "tool": self.name,
            }
            value.update(self._hardware_status())
            return value
        return {
            "available": False,
            "tool": self.name,
            "hardware_verified": False,
            "last_error": None,
            "last_result_at": None,
            "reason": f"{self.name} executable was not found",
        }

    def _run(
        self,
        command: list[str],
        request: ScanRequest,
        session_id: str,
        cancel_event: threading.Event,
        on_record: RecordCallback,
        parser: Callable[[str, str], EvidenceRecord | None],
        on_process: ProcessCallback | None,
    ) -> BackendRunResult:
        def handle_line(line: str) -> None:
            record = parser(line, session_id)
            if record is not None:
                on_record(record)

        return self.runner.run(
            command,
            request.duration_seconds,
            cancel_event,
            handle_line,
            on_process=on_process,
        )


class Rtl433Backend(SubprocessBackend):
    name = "rtl_433"

    def build_command(self, request: ScanRequest) -> list[str]:
        command = [
            self.executable,
            "-F",
            "json",
            "-M",
            "time:iso",
            "-T",
            str(request.duration_seconds),
        ]
        for frequency in request.frequencies_hz:
            command.extend(["-f", str(frequency)])
        return command

    def run(
        self,
        request: ScanRequest,
        session_id: str,
        cancel_event: threading.Event,
        on_record: RecordCallback,
        on_process: ProcessCallback | None = None,
    ) -> BackendRunResult:
        return self._run(
            self.build_command(request),
            request,
            session_id,
            cancel_event,
            on_record,
            parse_rtl_433_line,
            on_process,
        )


class RtlPowerBackend(SubprocessBackend):
    name = "rtl_power"

    def build_command(self, request: ScanRequest) -> list[str]:
        padding_hz = 500000
        low_hz = max(1, min(request.frequencies_hz) - padding_hz)
        high_hz = max(request.frequencies_hz) + padding_hz
        return [
            self.executable,
            "-f",
            f"{low_hz}:{high_hz}:1000",
            "-g",
            "0",
            "-i",
            "1",
            "-e",
            str(request.duration_seconds),
            "-1",
        ]

    def run(
        self,
        request: ScanRequest,
        session_id: str,
        cancel_event: threading.Event,
        on_record: RecordCallback,
        on_process: ProcessCallback | None = None,
    ) -> BackendRunResult:
        return self._run(
            self.build_command(request),
            request,
            session_id,
            cancel_event,
            on_record,
            parse_rtl_power_line,
            on_process,
        )


class RtlTcpBackend(SubprocessBackend):
    name = "rtl_tcp"

    def status(self) -> dict[str, object]:
        value = super().status()
        value.update(
            {
                "decode": False,
                "scan": False,
                "role": "availability and health only",
                "reason": (
                    "rtl_tcp executable found; health only, decoding is not enabled"
                    if value["available"]
                    else "rtl_tcp executable was not found; health only"
                ),
            }
        )
        return value


class RtlSdrBackend(SubprocessBackend):
    """Bounded raw unsigned-I/Q capture using the rtl_sdr CLI."""

    name = "rtl_sdr"

    def build_command(self, request: CaptureRequest, output_path: Path) -> list[str]:
        sample_count = min(
            request.duration_seconds * request.sample_rate_hz,
            MAX_CAPTURE_BYTES // 2,
        )
        return [
            self.executable,
            "-f",
            str(request.frequency_hz),
            "-s",
            str(request.sample_rate_hz),
            "-n",
            str(sample_count),
            str(output_path),
        ]

    def run_capture(
        self,
        request: CaptureRequest,
        output_path: Path,
        cancel_event: threading.Event,
        on_process: ProcessCallback | None = None,
    ) -> BackendRunResult:
        return self.runner.run_capture(
            self.build_command(request, output_path),
            request.duration_seconds,
            cancel_event,
            on_process=on_process,
        )

    def status(self) -> dict[str, object]:
        value = super().status()
        value.update(
            {
                "capture": bool(value["available"]),
                "format": "cu8",
                "reason": (
                    str(value["reason"])
                    if value["available"]
                    else "rtl_sdr executable was not found"
                ),
            }
        )
        return value


class BackendManager:
    """Select a decoder backend without treating rtl_tcp as a decoder."""

    def __init__(self, config: AppConfig):
        self.rtl433 = Rtl433Backend(config.rtl433_executable)
        self.rtl_power = RtlPowerBackend(config.rtl_power_executable)
        self.rtl_tcp = RtlTcpBackend(config.rtl_tcp_executable)
        self.rtl_sdr = RtlSdrBackend(config.rtl_sdr_executable)

    def select(self) -> Rtl433Backend | RtlPowerBackend | None:
        for backend in (self.rtl433, self.rtl_power):
            if backend.status()["available"]:
                return backend
        return None

    def select_capture(self) -> RtlSdrBackend | None:
        return self.rtl_sdr if self.rtl_sdr.status()["available"] else None

    def health(self) -> dict[str, object]:
        statuses = {
            "rtl_433": self.rtl433.status(),
            "rtl_power": self.rtl_power.status(),
            "rtl_tcp": self.rtl_tcp.status(),
            "rtl_sdr": self.rtl_sdr.status(),
        }
        selected = self.select()
        if selected is None:
            return {
                "status": "degraded",
                "receive_only": True,
                "selected_backend": None,
                "backends": statuses,
                "reason": "No supported SDR backend is available",
            }
        selected_status = statuses[selected.name]
        if selected_status.get("hardware_verified") is not True:
            return {
                "status": "degraded",
                "receive_only": True,
                "selected_backend": selected.name,
                "backends": statuses,
                "reason": str(selected_status.get("reason", "SDR hardware is unverified")),
            }
        return {
            "status": "ok",
            "receive_only": True,
            "selected_backend": selected.name,
            "backends": statuses,
        }
