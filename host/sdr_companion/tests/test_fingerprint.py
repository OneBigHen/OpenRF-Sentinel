import unittest

try:
    from sdr_companion.evidence import EvidenceRecord
    from sdr_companion.fingerprint import behavior_changed, build_fingerprint, fingerprint_similarity, score_interest
except ModuleNotFoundError:
    from evidence import EvidenceRecord
    from fingerprint import behavior_changed, build_fingerprint, fingerprint_similarity, score_interest


class FingerprintTests(unittest.TestCase):
    def record(self, pulse=136, device="abc"):
        return EvidenceRecord(
            session_id="s",
            observed_at="2026-08-11T00:00:00Z",
            source="rtl_433",
            kind="decoded",
            data={"model": "2GIG", "id": device, "pulse_us": pulse, "rssi_dbm": -55},
            frequency_hz=345000000,
        )

    def test_minor_variation_is_stable_and_identity_is_strong(self):
        left = build_fingerprint(self.record(136))
        right = build_fingerprint(self.record(141))
        self.assertEqual(left.fingerprint_hash, right.fingerprint_hash)
        self.assertEqual(fingerprint_similarity(left.features, right.features), 1.0)

    def test_unknown_same_frequency_is_not_merged_without_features(self):
        left = build_fingerprint(self.record(100, ""))
        right = build_fingerprint(self.record(300, ""))
        self.assertEqual(fingerprint_similarity(left.features, right.features), 0.0)

    def test_interest_exposes_components_and_downranks_known_background(self):
        result = score_interest(8, True, -50, known_background=True)
        self.assertEqual(set(result.components), {"novelty", "persistence", "behavioral_change", "prominence", "uncertainty"})
        self.assertTrue(any("down-ranked" in reason for reason in result.reasons))

    def test_signal_measurements_do_not_change_identity_but_material_change_is_visible(self):
        baseline = self.record()
        baseline.data["power_db"] = -50
        left = build_fingerprint(baseline).features
        changed = self.record()
        changed.data["power_db"] = -30
        changed.data["repetition_interval_ms"] = 500
        right = build_fingerprint(changed).features
        self.assertEqual(build_fingerprint(self.record()).fingerprint_hash,
                         build_fingerprint(changed).fingerprint_hash)
        self.assertTrue(behavior_changed(right, left))


if __name__ == "__main__":
    unittest.main()
