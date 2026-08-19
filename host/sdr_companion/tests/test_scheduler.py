import time
import unittest

try:
    from sdr_companion.evidence import EvidenceRecord
except ModuleNotFoundError:
    from evidence import EvidenceRecord

try:
    from sdr_companion.scheduler import DiscoveryScheduler
except ModuleNotFoundError:
    from scheduler import DiscoveryScheduler


class DiscoverySchedulerTests(unittest.TestCase):
    def test_scheduler_is_bounded_receive_only_and_recovers_from_active_scan(self):
        calls = []

        def start_scan(payload):
            calls.append(payload)
            if len(calls) == 1:
                raise RuntimeError("active")
            return type("Session", (), {"session_id": "scan-2"})()

        scheduler = DiscoveryScheduler(
            start_scan,
            lambda: {"high_watermark": False},
            (433920000,),
            duration_seconds=1,
            interval_seconds=0.02,
        )
        scheduler.start()
        time.sleep(0.07)
        scheduler.stop()
        status = scheduler.status()
        self.assertGreaterEqual(status["runs"], 2)
        self.assertGreaterEqual(status["skipped"], 1)
        self.assertEqual(status["sentinel_calls"], 0)
        self.assertEqual(calls[0]["duration_seconds"], 1)

    def test_high_watermark_skips_without_fake_success(self):
        calls = []
        scheduler = DiscoveryScheduler(
            lambda payload: calls.append(payload),
            lambda: {"high_watermark": True},
            (315000000,),
            interval_seconds=1,
        )
        scheduler.start()
        scheduler.run_once()
        scheduler.stop()
        self.assertEqual(calls, [])
        self.assertEqual(scheduler.status()["last_error"], "catalog_high_watermark")

    def test_repeated_unknown_activity_queues_a_bounded_targeted_revisit(self):
        scheduler = DiscoveryScheduler(
            lambda _payload: None,
            lambda: {"high_watermark": False},
            (433920000,),
        )
        scheduler.record_observations(
            [
                EvidenceRecord(
                    "s1", "2026-08-11T12:00:00Z", "rtl_power", "spectrum_sample",
                    {"power_db": -60}, 433920000,
                ),
                EvidenceRecord(
                    "s1", "2026-08-11T12:00:01Z", "rtl_power", "spectrum_sample",
                    {"power_db": -40}, 433920000,
                ),
            ]
        )
        status = scheduler.status()
        self.assertEqual(status["pending_targeted_frequencies"], [433920000])
        self.assertEqual(status["baseline_windows"]["433920000:12"]["samples"], 2)
        self.assertEqual(status["sentinel_calls"], 0)


if __name__ == "__main__":
    unittest.main()
