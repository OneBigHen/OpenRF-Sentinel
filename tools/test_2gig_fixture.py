#!/usr/bin/env python3
import json
import tempfile
import unittest
from pathlib import Path

from collect_2gig_fixture import normalize_pulses, select_firmware_sha, validate_fixture


class FixtureFormatTests(unittest.TestCase):
    def test_firmware_sha_prefers_verified_device_metadata(self):
        self.assertEqual(
            select_firmware_sha(None, {"firmware_sha": "a" * 40}),
            "a" * 40,
        )

    def test_normalization_merges_only_adjacent_same_sign_runs(self):
        self.assertEqual(normalize_pulses([100, 40, -140, 80, -20]), [140, -140, 80, -20])

    def test_valid_crc_fixture_is_consistent(self):
        packet = "A1A2B3A21190"
        record = {
            "schema_version": 1,
            "fixture_id": "sample-door-open-1",
            "sensor_name": "Sample Door",
            "physical_action": "open",
            "captured_at": "2026-08-11T18:00:00+00:00",
            "firmware_sha": "unverified-live",
            "frequency_hz": 345000000,
            "rssi_dbm": -70,
            "crc_valid": True,
            "packet_hex": packet,
            "raw_pulses_us": [140, -140, 70, -70],
            "normalized_pulses_us": [140, -140, 70, -70],
            "device_id": "1A2B3",
            "channel": 10,
            "status_byte": 162,
        }
        self.assertEqual(validate_fixture(record), [])
        self.assertNotEqual(validate_fixture(record, strict=True), [])

    def test_validator_rejects_changed_status_metadata(self):
        record = {
            "schema_version": 1,
            "fixture_id": "bad",
            "sensor_name": "Sample Door",
            "physical_action": "close",
            "captured_at": "2026-08-11T18:00:00+00:00",
            "firmware_sha": "unverified-live",
            "frequency_hz": 345000000,
            "rssi_dbm": -70,
            "crc_valid": True,
            "packet_hex": "A1A2B3A21190",
            "raw_pulses_us": [140, -140],
            "normalized_pulses_us": [140, -140],
            "device_id": "1A2B3",
            "channel": 10,
            "status_byte": 128,
        }
        self.assertTrue(any("status_byte" in error for error in validate_fixture(record)))

    def test_json_round_trip_does_not_crash(self):
        record = {"schema_version": 1, "fixture_id": "noise", "physical_action": "noise"}
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "noise.json"
            path.write_text(json.dumps(record), encoding="utf-8")
            self.assertEqual(json.loads(path.read_text(encoding="utf-8"))["fixture_id"], "noise")


if __name__ == "__main__":
    unittest.main()
