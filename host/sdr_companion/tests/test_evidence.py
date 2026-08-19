import json
import tempfile
import unittest
from pathlib import Path

try:
    from sdr_companion.evidence import (
        EvidenceRecord,
        EvidenceStore,
        parse_rtl_433_line,
        parse_rtl_power_line,
    )
except ModuleNotFoundError:  # The requested unittest command uses the package as top-level.
    from evidence import EvidenceRecord, EvidenceStore, parse_rtl_433_line, parse_rtl_power_line


class EvidenceParsingTests(unittest.TestCase):
    def test_rtl_433_json_is_preserved_as_decoded_evidence(self):
        record = parse_rtl_433_line(
            '{"time":"2026-08-02T12:00:00Z","model":"DemoSensor",'
            '"id":42,"frequency":433.92,"rssi":-41.5}',
            "session-1",
        )

        self.assertIsInstance(record, EvidenceRecord)
        self.assertEqual(record.source, "rtl_433")
        self.assertEqual(record.kind, "decoded")
        self.assertEqual(record.frequency_hz, 433920000)
        self.assertEqual(record.data["model"], "DemoSensor")

    def test_rtl_power_csv_is_spectrum_evidence_not_a_decode(self):
        record = parse_rtl_power_line(
            "2026-08-02, 12:00:00, 433000000, 434000000, 1000, 12, -38.25",
            "session-2",
        )

        self.assertIsNotNone(record)
        self.assertEqual(record.source, "rtl_power")
        self.assertEqual(record.kind, "spectrum_sample")
        self.assertEqual(record.frequency_hz, 433500000)
        self.assertNotIn("model", record.data)

    def test_invalid_tool_lines_are_ignored(self):
        self.assertIsNone(parse_rtl_433_line("not json", "session-1"))
        self.assertIsNone(parse_rtl_power_line("header only", "session-1"))


class EvidenceStoreTests(unittest.TestCase):
    def test_records_are_written_as_one_json_object_per_line(self):
        with tempfile.TemporaryDirectory() as temporary:
            store = EvidenceStore(Path(temporary))
            record = parse_rtl_433_line(
                '{"time":"2026-08-02T12:00:00Z","model":"DemoSensor"}',
                "session-3",
            )
            self.assertIsNotNone(record)
            store.append(record)

            evidence_path = Path(temporary) / "evidence" / "session-3.jsonl"
            lines = evidence_path.read_text(encoding="utf-8").splitlines()
            self.assertEqual(len(lines), 1)
            self.assertEqual(json.loads(lines[0])["session_id"], "session-3")
            self.assertEqual(store.read("session-3")[0].data["model"], "DemoSensor")

    def test_public_session_manifest_is_atomic_and_readable(self):
        with tempfile.TemporaryDirectory() as temporary:
            store = EvidenceStore(Path(temporary))
            store.save_session({"session_id": "session-4", "kind": "scan", "state": "completed"})

            self.assertEqual(
                store.read_sessions(),
                [{"kind": "scan", "session_id": "session-4", "state": "completed"}],
            )
            self.assertFalse((Path(temporary) / "sessions" / "session-4.tmp").exists())


if __name__ == "__main__":
    unittest.main()
