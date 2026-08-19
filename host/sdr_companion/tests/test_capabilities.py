import json
import unittest
from unittest.mock import patch

try:
    from sdr_companion.backends import BackendManager
    from sdr_companion.capabilities import CapabilityProvider
    from sdr_companion.config import AppConfig
except ModuleNotFoundError:  # The requested unittest command uses the package as top-level.
    from backends import BackendManager
    from capabilities import CapabilityProvider
    from config import AppConfig


class CapabilityTests(unittest.TestCase):
    def test_document_is_beginner_friendly_and_honest_when_tools_are_missing(self):
        with patch("shutil.which", return_value=None):
            config = AppConfig()
            document = CapabilityProvider(config, BackendManager(config)).document()

        self.assertTrue(document["service"]["receive_only"])
        self.assertEqual(document["scan"]["max_duration_seconds"], 60)
        self.assertEqual(document["scan"]["max_frequencies"], 5)
        self.assertEqual(document["scan"]["default_frequencies_hz"], [315000000, 345000000, 433920000, 868300000, 915000000])
        self.assertTrue(any("/api/v1/captures" in item for item in document["capture"]["api"]))
        self.assertIn("GET /api/v1/sessions", document["scan"]["api"])
        self.assertEqual(document["service"]["console_path"], "/")
        self.assertEqual(document["backends"]["status"], "degraded")
        self.assertIn("No supported SDR backend", document["backends"]["reason"])
        self.assertFalse(document["backends"]["backends"]["rtl_tcp"]["decode"])
        self.assertNotIn("transmit_api", document)


if __name__ == "__main__":
    unittest.main()
