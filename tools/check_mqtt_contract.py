#!/usr/bin/env python3
"""Check the pack's Sentinel/Explorer MQTT namespace boundary."""

from __future__ import annotations

import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    sentinel = (ROOT / "src/mqtt.cpp").read_text(encoding="utf-8")
    explorer_config = (ROOT / "host/sdr_companion/config.py").read_text(encoding="utf-8")
    explorer_model = (ROOT / "host/sdr_companion/mqtt_model.py").read_text(encoding="utf-8")
    failures: list[str] = []

    required_sentinel = (
        'baseTopic = "openrf/sentinel/"',
        'baseTopic + "/health"',
        'baseTopic + "/radio/status"',
        'baseTopic + "/radio/rx"',
        'baseTopic + "/security/"',
        'securityTopic + "/diagnostics"',
        'doc["status_byte"]',
        'status_byte", "Raw Status Byte"',
    )
    for fragment in required_sentinel:
        if fragment not in sentinel:
            failures.append(f"Sentinel contract fragment missing: {fragment}")
    if 'baseTopic + "/rxslot/' in sentinel:
        failures.append("Sentinel source still publishes the legacy rxslot namespace")
    if 'baseTopic + "/rx"' in sentinel:
        failures.append("Sentinel discovery still references the legacy raw-radio topic")

    required_explorer = (
        'mqtt_topic_prefix: str = "openrf/explorer/sdr-companion"',
        'OPENRF_SDR_MQTT_TOPIC_PREFIX", "openrf/explorer/sdr-companion"',
        'openrf/explorer/',
    )
    for fragment in required_explorer:
        if fragment not in explorer_config and fragment not in explorer_model:
            failures.append(f"Explorer contract fragment missing: {fragment}")

    if failures:
        for failure in failures:
            print(f"FAIL {failure}", file=sys.stderr)
        return 1
    print("PASS MQTT contract: Sentinel and Explorer namespaces are separated")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
