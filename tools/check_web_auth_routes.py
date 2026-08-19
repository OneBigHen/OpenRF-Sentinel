#!/usr/bin/env python3
"""Fail if an ESP32 WebServer route bypasses the shared auth wrapper."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


UPLOAD_ROUTES = {
    "/api/system/restore",
    "/api/system/ota",
    "/api/system/uploadfs",
    "/api/system/ui",
}


def check(source: str) -> list[str]:
    web_begin = source.find("void webBegin()")
    if web_begin < 0:
        return ["webBegin() was not found"]

    registrations = re.findall(r"^\s*server\.on\(.*$", source[web_begin:], re.MULTILINE)
    failures: list[str] = []
    if not registrations:
        failures.append("no server.on registrations found")

    for line in registrations:
        if "authenticatedHandler(" not in line:
            failures.append(f"route lacks authenticatedHandler: {line.strip()}")
        route_match = re.search(r'server\.on\("([^"]+)"', line)
        route = route_match.group(1) if route_match else None
        if route and "authenticatedUploadHandler(" not in line:
            if route in UPLOAD_ROUTES:
                failures.append(f"upload route lacks authenticatedUploadHandler: {route}")

    not_found = re.search(r"^\s*server\.onNotFound\((.*)$", source[web_begin:], re.MULTILINE)
    if not not_found or "authenticatedHandler(" not in not_found.group(1):
        failures.append("onNotFound lacks authenticatedHandler")
    return failures


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("source", nargs="?", default="src/web.cpp")
    args = parser.parse_args()
    failures = check(Path(args.source).read_text(encoding="utf-8"))
    if failures:
        for failure in failures:
            print(f"FAIL: {failure}", file=sys.stderr)
        return 1
    route_count = len(re.findall(r"^\s*server\.on\(.*$", Path(args.source).read_text(encoding="utf-8"), re.MULTILINE))
    print(f"PASS WebServer auth coverage: {route_count} routes + not-found + {len(UPLOAD_ROUTES)} upload callbacks")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
