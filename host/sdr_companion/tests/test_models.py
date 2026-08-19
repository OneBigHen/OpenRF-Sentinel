import unittest

try:
    from sdr_companion.models import (
        CaptureRequest,
        CURATED_FREQUENCIES_HZ,
        ScanRequest,
        ScanState,
        ValidationError,
    )
except ModuleNotFoundError:  # The requested unittest command uses the package as top-level.
    from models import CaptureRequest, CURATED_FREQUENCIES_HZ, ScanRequest, ScanState, ValidationError


class ScanRequestTests(unittest.TestCase):
    def test_defaults_are_bounded_and_curated(self):
        request = ScanRequest.from_payload({})

        self.assertEqual(request.duration_seconds, 10)
        self.assertEqual(request.frequencies_hz, CURATED_FREQUENCIES_HZ)
        self.assertLessEqual(len(request.frequencies_hz), 5)

    def test_accepts_only_curated_frequencies_and_bounded_duration(self):
        request = ScanRequest.from_payload(
            {"duration_seconds": 3, "frequencies_hz": [315000000, 915000000]}
        )

        self.assertEqual(request.duration_seconds, 3)
        self.assertEqual(request.frequencies_hz, (315000000, 915000000))

    def test_rejects_unbounded_or_arbitrary_scan_requests(self):
        for payload in (
            {"duration_seconds": 0},
            {"duration_seconds": 61},
            {"frequencies_hz": [315000000, 345000000, 433920000, 868300000, 915000000, 123000000]},
            {"frequencies_hz": [433921000]},
        ):
            with self.subTest(payload=payload):
                with self.assertRaises(ValidationError):
                    ScanRequest.from_payload(payload)

    def test_raw_capture_is_single_frequency_and_byte_bounded(self):
        request = CaptureRequest.from_payload(
            {"duration_seconds": 5, "frequency_hz": 345000000, "sample_rate_hz": 1024000}
        )
        self.assertEqual(request.frequency_hz, 345000000)
        self.assertEqual(request.sample_rate_hz, 1024000)

        with self.assertRaises(ValidationError):
            CaptureRequest.from_payload({"frequency_hz": 433921000})
        with self.assertRaises(ValidationError):
            CaptureRequest.from_payload({"duration_seconds": 30, "sample_rate_hz": 2400000})


class ScanStateTests(unittest.TestCase):
    def test_public_states_match_the_service_contract(self):
        self.assertEqual(
            {state.value for state in ScanState},
            {"idle", "running", "completed", "cancelled", "failed"},
        )


if __name__ == "__main__":
    unittest.main()
