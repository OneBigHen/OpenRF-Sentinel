#!/usr/bin/env python3
"""Keep the idle firmware loop feeding its recovery watchdog."""

from pathlib import Path
import sys


source = Path("src/main.cpp").read_text(encoding="utf-8")
loop_start = source.find("void loop()")
if loop_start < 0:
    print("FAIL: src/main.cpp has no loop()", file=sys.stderr)
    raise SystemExit(1)

loop = source[loop_start:]
feed = loop.find("runtimeGuardFeed();")
mqtt = loop.find("mqttLoop();")
health = loop.find("const uint32_t now = millis();")
if not (mqtt >= 0 and feed > mqtt and health > feed):
    print(
        "FAIL: loop() must feed runtimeGuard after module service and before health work",
        file=sys.stderr,
    )
    raise SystemExit(1)

print("PASS: idle loop feeds runtime watchdog")
