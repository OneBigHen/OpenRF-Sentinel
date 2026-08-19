#!/usr/bin/env python3
"""Keep configured Wi-Fi boot in station mode until association fails."""

from pathlib import Path
import sys


source = Path("src/wifi.cpp").read_text(encoding="utf-8")
begin = source.index("void wifiBegin()")
end = source.index("void wifiLoop()", begin)
configured = source[begin:end]
sta_mode = configured.find("WiFi.mode(WIFI_STA);")
begin_call = configured.find("WiFi.begin(")
setup_ap = configured.find("startSetupAccessPoint();")
if sta_mode < 0 or begin_call < 0 or sta_mode > begin_call or 0 <= setup_ap < begin_call:
    print("FAIL: configured Wi-Fi boot must enter STA before WiFi.begin", file=sys.stderr)
    raise SystemExit(1)

loop = source[end:]
if "!setupApRunning" not in loop or "startSetupAccessPoint();" not in loop:
    print("FAIL: Wi-Fi loop must retain setup AP as association fallback", file=sys.stderr)
    raise SystemExit(1)

print("PASS: configured Wi-Fi boots STA-first with AP fallback")
