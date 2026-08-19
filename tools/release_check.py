"""Small source-tree checks required before creating a release artifact."""

from __future__ import annotations

import re
import subprocess
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    version = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise SystemExit("VERSION is not semantic major.minor.patch")
    tracked_bins = subprocess.run(
        ["git", "ls-files", "serve/*.bin"], cwd=ROOT, check=True, capture_output=True, text=True
    ).stdout.strip()
    if tracked_bins:
        raise SystemExit(f"generated firmware remains tracked: {tracked_bins}")
    if "#define FW_VERSION OPENRF_PRODUCT_VERSION" not in (
        ROOT / "include/version.h"
    ).read_text(encoding="utf-8"):
        raise SystemExit("firmware version is not sourced from build metadata")
    platformio = (ROOT / "platformio.ini").read_text(encoding="utf-8")
    required_pins = (
        "platform = espressif32@7.0.1",
        "platform = espressif8266@4.2.1",
        "jgromes/RadioLib@7.7.1",
        "knolleary/PubSubClient@2.8.0",
        "bblanchon/ArduinoJson@7.4.3",
    )
    missing_pins = [pin for pin in required_pins if pin not in platformio]
    if missing_pins:
        raise SystemExit(f"unpinned build dependency: {missing_pins[0]}")
    for schema in (
        ROOT / "schemas/ai_explanation.schema.json",
        ROOT / "schemas/explorer_observation.schema.json",
        ROOT / "schemas/security_observation.schema.json",
    ):
        if not schema.is_file():
            raise SystemExit(f"missing checked-in schema: {schema.relative_to(ROOT)}")
    print(f"release source check passed: v{version}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
