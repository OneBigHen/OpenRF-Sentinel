import os
import unittest
from unittest.mock import patch

try:
    from sdr_companion.config import AppConfig
    from sdr_companion.mqtt_model import MqttDiscovery, MqttPayloads, MqttPublisher, MqttTopics
except ModuleNotFoundError:  # The requested unittest command uses the package as top-level.
    from config import AppConfig
    from mqtt_model import MqttDiscovery, MqttPayloads, MqttPublisher, MqttTopics


class ConfigTests(unittest.TestCase):
    def test_defaults_bind_to_loopback_and_do_not_enable_mqtt(self):
        with patch.dict(os.environ, {}, clear=True):
            config = AppConfig.from_env()

        self.assertEqual(config.host, "127.0.0.1")
        self.assertFalse(config.mqtt_enabled)
        self.assertNotIn("mqtt_password", config.public_dict())

    def test_mqtt_values_are_read_from_environment_and_redacted_publicly(self):
        with patch.dict(
            os.environ,
            {
                "OPENRF_SDR_MQTT_ENABLED": "true",
                "OPENRF_SDR_MQTT_HOST": "broker.local",
                "OPENRF_SDR_MQTT_USERNAME": "operator",
                "OPENRF_SDR_MQTT_PASSWORD": "do-not-print",
                "OPENRF_SDR_MQTT_DISCOVERY": "true",
            },
            clear=True,
        ):
            config = AppConfig.from_env()

        self.assertTrue(config.mqtt_enabled)
        self.assertEqual(config.mqtt_host, "broker.local")
        self.assertTrue(config.mqtt_discovery_enabled)
        self.assertNotIn("do-not-print", repr(config.public_dict()))


class MqttModelTests(unittest.TestCase):
    def setUp(self):
        self.topics = MqttTopics("openrf/explorer/toytime")

    def test_topics_are_stable_and_session_scoped(self):
        self.assertEqual(self.topics.availability, "openrf/explorer/toytime/availability")
        self.assertEqual(self.topics.health, "openrf/explorer/toytime/health")
        self.assertEqual(self.topics.capabilities, "openrf/explorer/toytime/capabilities")
        self.assertEqual(
            self.topics.scan_status("session-1"),
            "openrf/explorer/toytime/sessions/session-1/status",
        )
        self.assertEqual(
            self.topics.scan_evidence("session-1"),
            "openrf/explorer/toytime/scans/session-1/evidence",
        )
        self.assertEqual(
            self.topics.capture_status("session-1"),
            "openrf/explorer/toytime/captures/session-1/status",
        )
        self.assertEqual(
            self.topics.command_capture_start,
            "openrf/explorer/toytime/commands/capture/start",
        )
        self.assertEqual(self.topics.observations, "openrf/explorer/toytime/observations")
        self.assertEqual(self.topics.interesting, "openrf/explorer/toytime/interesting")
        self.assertEqual(
            self.topics.cluster("abc123"), "openrf/explorer/toytime/clusters/abc123"
        )

    def test_default_explorer_namespace_is_explicitly_separate(self):
        self.assertEqual(AppConfig().mqtt_topic_prefix, "openrf/explorer/sdr-companion")

    def test_openrf_non_explorer_namespaces_are_rejected(self):
        with self.assertRaises(ValueError):
            AppConfig(mqtt_topic_prefix="openrf/sdr_companion")

    def test_explorer_cannot_use_the_sentinel_namespace(self):
        with self.assertRaises(ValueError):
            AppConfig(mqtt_topic_prefix="openrf/sentinel/node")
        with self.assertRaises(ValueError):
            AppConfig(mqtt_topic_prefix="openrf")
        with self.assertRaises(ValueError):
            AppConfig(mqtt_discovery_prefix="openrf/sentinel-discovery")

    def test_payloads_are_json_friendly_and_do_not_add_transmit_controls(self):
        payload = MqttPayloads.scan_status(
            {"session_id": "session-1", "state": "completed", "evidence_count": 2}
        )

        self.assertEqual(payload["session_id"], "session-1")
        self.assertEqual(payload["state"], "completed")
        self.assertNotIn("command", payload)
        self.assertNotIn("transmit", payload)

    def test_availability_uses_the_standard_plain_state_payload(self):
        self.assertEqual(MqttPayloads.availability("online"), "online")

    def test_home_assistant_discovery_contains_availability_and_state_topics(self):
        discovery = MqttDiscovery("homeassistant", self.topics).messages()

        self.assertGreaterEqual(len(discovery), 2)
        for message in discovery:
            self.assertTrue(message.topic.startswith("homeassistant/"))
            self.assertEqual(message.payload["availability_topic"], self.topics.availability)
            self.assertTrue(
                "state_topic" in message.payload or "command_topic" in message.payload
            )
            self.assertTrue(message.payload["unique_id"].startswith("openrf_explorer_toytime_"))

        state_messages = [message for message in discovery if "state_topic" in message.payload]
        self.assertTrue(any("json_attributes_topic" in message.payload for message in state_messages))
        self.assertTrue(any(message.payload.get("state_topic") == self.topics.interesting for message in state_messages))

    def test_configured_publisher_is_real_but_degrades_if_tool_is_missing(self):
        config = AppConfig(mqtt_enabled=True)
        publisher = MqttPublisher(config)
        self.assertEqual(publisher.health()["status"], "degraded")
        with patch("socket.create_connection", side_effect=OSError("broker unavailable")):
            self.assertFalse(publisher.publish("openrf/explorer/toytime/test", {"state": "ok"}))
        self.assertEqual(publisher.health()["status"], "degraded")

    def test_publisher_rejects_direct_openrf_topics_outside_explorer_prefix(self):
        publisher = MqttPublisher(AppConfig(mqtt_enabled=True))
        self.assertFalse(publisher.publish("openrf/sentinel/node/rxslot/1/state", {}))
        self.assertIn("outside the Explorer namespace", publisher.health()["reason"])

    def test_publisher_rejects_unowned_non_explorer_namespaces(self):
        publisher = MqttPublisher(AppConfig(mqtt_enabled=True))
        self.assertFalse(publisher.publish("other/service/status", {}))
        self.assertIn("outside the Explorer namespace", publisher.health()["reason"])

    def test_publisher_keeps_credentials_out_of_process_arguments(self):
        config = AppConfig(
            mqtt_enabled=True,
            mqtt_topic_prefix="openrf/explorer/toytime",
            mqtt_username="operator",
            mqtt_password="secret-value",
        )

        class FakeSocket:
            def __init__(self):
                self.sent = []

            def settimeout(self, _timeout):
                return None

            def sendall(self, value):
                self.sent.append(value)

            def recv(self, _size):
                return b"\x20\x02\x00\x00"

            def close(self):
                return None

        fake_socket = FakeSocket()
        with patch("socket.create_connection", return_value=fake_socket), patch(
            "subprocess.run"
        ) as run:
            publisher = MqttPublisher(config)
            self.assertTrue(publisher.publish("openrf/explorer/toytime/test", {"state": "ok"}))

        run.assert_not_called()
        self.assertTrue(any(b"secret-value" in packet for packet in fake_socket.sent))


if __name__ == "__main__":
    unittest.main()
