import os
from pathlib import Path
import unittest
from unittest.mock import patch

try:
    from sdr_companion.backends import (
        BackendManager,
        ProcessHandle,
        Rtl433Backend,
        RtlPowerBackend,
        RtlSdrBackend,
        RtlTcpBackend,
    )
    from sdr_companion.config import AppConfig
    from sdr_companion.models import CaptureRequest, ScanRequest
except ModuleNotFoundError:  # The requested unittest command uses the package as top-level.
    from backends import BackendManager, ProcessHandle, Rtl433Backend, RtlPowerBackend, RtlSdrBackend, RtlTcpBackend
    from config import AppConfig
    from models import CaptureRequest, ScanRequest


class BackendCommandTests(unittest.TestCase):
    def setUp(self):
        self.request = ScanRequest.from_payload(
            {"duration_seconds": 4, "frequencies_hz": [433920000, 915000000]}
        )

    def test_rtl_433_command_is_fixed_json_receive_only(self):
        command = Rtl433Backend("/usr/bin/rtl_433").build_command(self.request)

        self.assertEqual(command[0], "/usr/bin/rtl_433")
        self.assertIn("-F", command)
        self.assertIn("json", command)
        self.assertIn("-T", command)
        self.assertIn("4", command)
        self.assertEqual(command.count("-f"), 2)
        self.assertNotIn("--exec", command)
        self.assertNotIn("--mqtt", command)

    def test_rtl_power_command_is_fixed_and_bounded(self):
        command = RtlPowerBackend("/usr/bin/rtl_power").build_command(self.request)

        self.assertEqual(command[0], "/usr/bin/rtl_power")
        self.assertIn("-f", command)
        self.assertIn("-e", command)
        self.assertIn("4", command)
        self.assertIn("-1", command)
        self.assertNotIn("--output", command)

    def test_rtl_sdr_command_is_fixed_raw_iq_and_bounded(self):
        request = CaptureRequest.from_payload(
            {"duration_seconds": 2, "frequency_hz": 345000000, "sample_rate_hz": 1024000}
        )
        command = RtlSdrBackend("/usr/bin/rtl_sdr").build_command(
            request, Path("/var/lib/openrf-sdr-companion/captures/demo.cu8")
        )
        self.assertEqual(command[:1], ["/usr/bin/rtl_sdr"])
        self.assertEqual(
            command[1:7], ["-f", "345000000", "-s", "1024000", "-n", "2048000"]
        )
        self.assertTrue(command[-1].endswith("demo.cu8"))
        self.assertNotIn("--exec", command)


class BackendAvailabilityTests(unittest.TestCase):
    def test_rtl_tcp_is_health_only_even_when_available(self):
        with patch("shutil.which", return_value="/usr/bin/rtl_tcp"):
            status = RtlTcpBackend("rtl_tcp").status()

        self.assertTrue(status["available"])
        self.assertFalse(status["decode"])
        self.assertIn("health", status["reason"])

    def test_manager_reports_degraded_without_any_supported_tool(self):
        config = AppConfig()
        with patch("shutil.which", return_value=None):
            manager = BackendManager(config)
            self.assertIsNone(manager.select())
            health = manager.health()

        self.assertEqual(health["status"], "degraded")
        self.assertIn("No supported SDR backend", health["reason"])

    def test_tool_presence_does_not_fake_hardware_health(self):
        config = AppConfig()
        with patch("shutil.which", return_value="/usr/bin/sdr-tool"):
            manager = BackendManager(config)
            self.assertEqual(manager.health()["status"], "degraded")
            self.assertIn("not been verified", manager.health()["reason"])

            manager.rtl433.record_result(True)
            self.assertEqual(manager.health()["status"], "ok")
            self.assertTrue(manager.health()["backends"]["rtl_433"]["hardware_verified"])

            manager.rtl433.record_result(False, "USB device missing")
            self.assertEqual(manager.health()["status"], "degraded")
            self.assertIn("USB device missing", manager.health()["reason"])


class ProcessCancellationTests(unittest.TestCase):
    def test_posix_process_handle_terminates_the_process_group(self):
        if os.name == "nt":
            self.skipTest("POSIX process-group assertion")

        class FakeProcess:
            pid = 1234

            def poll(self):
                return None

            def wait(self, timeout=None):
                return 0

            def kill(self):
                return None

        process = FakeProcess()
        with patch("os.getpgid", return_value=1234), patch("os.killpg") as killpg:
            ProcessHandle(process).cancel()

        killpg.assert_called_once()
        self.assertEqual(killpg.call_args.args[0], 1234)


if __name__ == "__main__":
    unittest.main()
