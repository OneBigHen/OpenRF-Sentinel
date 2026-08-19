#!/usr/bin/env python3
"""Collect one labeled Sentinel packet or validate a fixture corpus."""

from __future__ import annotations

import argparse
import datetime as dt
import json
import re
import sys
import time
from pathlib import Path
from typing import Any, Iterable
from urllib.request import Request, urlopen

ACTIONS = {"open", "close", "heartbeat", "tamper", "battery_low", "noise"}
HEX_SHA = re.compile(r"^[0-9a-fA-F]{40}$")


def normalize_pulses(pulses: Iterable[int]) -> list[int]:
    normalized: list[int] = []
    for pulse in pulses:
        value = int(pulse)
        if value == 0:
            raise ValueError("pulses may not contain zero")
        if normalized and (normalized[-1] > 0) == (value > 0):
            normalized[-1] += value
        else:
            normalized.append(value)
    return normalized


def select_firmware_sha(explicit: str | None, status: dict[str, Any]) -> str:
    if explicit:
        return explicit
    reported = status.get("firmware_sha")
    if isinstance(reported, str) and HEX_SHA.fullmatch(reported):
        return reported
    return "unverified-live"


def validate_fixture(record: dict[str, Any], *, strict: bool = False) -> list[str]:
    required = {
        "schema_version", "fixture_id", "sensor_name", "physical_action",
        "captured_at", "firmware_sha", "frequency_hz", "rssi_dbm",
        "crc_valid", "packet_hex", "raw_pulses_us", "normalized_pulses_us",
    }
    errors = [f"missing {name}" for name in sorted(required - record.keys())]
    if errors:
        return errors
    if record["schema_version"] != 1:
        errors.append("schema_version must be 1")
    if record["physical_action"] not in ACTIONS:
        errors.append("physical_action is not supported")
    firmware_sha = record["firmware_sha"]
    if not isinstance(firmware_sha, str) or not firmware_sha:
        errors.append("firmware_sha must be a non-empty string")
    elif strict and not HEX_SHA.fullmatch(firmware_sha):
        errors.append("strict fixtures require a verified 40-character firmware_sha")
    if record["frequency_hz"] != 345000000:
        errors.append("frequency_hz must be 345000000")
    for field in ("raw_pulses_us", "normalized_pulses_us"):
        pulses = record[field]
        if not isinstance(pulses, list) or not pulses or not all(isinstance(x, int) and x for x in pulses):
            errors.append(f"{field} must be a non-empty signed integer list")
    if not isinstance(record["crc_valid"], bool):
        errors.append("crc_valid must be boolean")
    packet = record["packet_hex"]
    if packet is not None and (not isinstance(packet, str) or not re.fullmatch(r"[0-9A-Fa-f]{12}", packet)):
        errors.append("packet_hex must be null or six bytes of hex")
    if record["crc_valid"] and packet is None:
        errors.append("CRC-valid fixtures require packet_hex")
    if isinstance(record["raw_pulses_us"], list) and isinstance(record["normalized_pulses_us"], list):
        try:
            if normalize_pulses(record["raw_pulses_us"]) != record["normalized_pulses_us"]:
                errors.append("normalized_pulses_us does not match raw_pulses_us")
        except (TypeError, ValueError):
            pass
    if record["crc_valid"] and isinstance(packet, str):
        bytes_ = bytes.fromhex(packet)
        expected_channel = bytes_[0] >> 4
        expected_device = f"{((bytes_[0] & 0x0F) << 16 | bytes_[1] << 8 | bytes_[2]):05X}"
        if record.get("channel") != expected_channel:
            errors.append("channel does not match packet_hex")
        if str(record.get("device_id", "")).upper() != expected_device:
            errors.append("device_id does not match packet_hex")
        if record.get("status_byte") != bytes_[3]:
            errors.append("status_byte does not match packet_hex")
    return errors


def load_fixture(path: Path) -> dict[str, Any]:
    with path.open(encoding="utf-8") as stream:
        record = json.load(stream)
    if not isinstance(record, dict):
        raise ValueError("fixture root must be an object")
    return record


def fixture_paths(paths: Iterable[str]) -> list[Path]:
    found: list[Path] = []
    for value in paths:
        path = Path(value)
        if path.is_dir():
            found.extend(sorted(path.rglob("*.json")))
        elif path.suffix == ".json":
            found.append(path)
    return found


def fetch_json(base_url: str, endpoint: str) -> dict[str, Any]:
    request = Request(base_url.rstrip("/") + endpoint, headers={"Accept": "application/json"})
    with urlopen(request, timeout=5) as response:
        result = json.load(response)
    if not isinstance(result, dict):
        raise ValueError(f"{endpoint} did not return an object")
    return result


def collect_one(args: argparse.Namespace) -> int:
    status = fetch_json(args.device_url, "/api/status")
    slots = fetch_json(args.device_url, "/api/rxslots").get("slots", [])
    matches = [slot for slot in slots if slot.get("name") == args.sensor]
    if len(matches) != 1:
        raise RuntimeError(f"expected one slot named {args.sensor!r}, found {len(matches)}")
    target_device = str(matches[0].get("device_id", "")).upper()
    if args.action != "noise" and not target_device:
        raise RuntimeError(f"{args.sensor!r} has no enrolled device identity")

    baseline = fetch_json(args.device_url, "/api/radio/raw").get("sequence", 0)
    deadline = time.monotonic() + args.wait_seconds
    while time.monotonic() < deadline:
        raw = fetch_json(args.device_url, "/api/radio/raw")
        sequence = int(raw.get("sequence", 0))
        if not raw.get("available") or sequence <= baseline:
            time.sleep(0.15)
            continue
        analysis = fetch_json(args.device_url, "/api/analyzer")
        if int(analysis.get("sequence", -1)) != sequence:
            baseline = sequence
            continue
        packet = analysis.get("code_hex") if analysis.get("protocol") == "2GIG" else None
        device_id = str(analysis.get("device_id", "")).upper() or None
        if args.action != "noise" and device_id != target_device:
            baseline = sequence
            continue
        pulses = raw.get("raw", [])
        record: dict[str, Any] = {
            "schema_version": 1,
            "fixture_id": f"{args.sensor.lower().replace(' ', '-')}-{sequence}-{int(time.time())}",
            "sensor_name": args.sensor,
            "physical_action": args.action,
            "captured_at": dt.datetime.now(dt.timezone.utc).isoformat(),
            "firmware_sha": select_firmware_sha(args.firmware_sha, status),
            "frequency_hz": 345000000,
            "rssi_dbm": raw.get("rssi_dbm"),
            "crc_valid": packet is not None,
            "packet_hex": packet,
            "raw_pulses_us": pulses,
            "normalized_pulses_us": normalize_pulses(pulses),
            "capture_sequence": sequence,
            "duration_us": raw.get("duration_us"),
            "protocol": analysis.get("protocol"),
            "device_id": device_id,
            "channel": ((int(packet[0:2], 16) >> 4) if packet else None),
            "status_byte": (int(packet[6:8], 16) if packet else None),
        }
        errors = validate_fixture(record)
        if errors:
            raise RuntimeError("invalid captured fixture: " + "; ".join(errors))
        output = Path(args.output_dir)
        output.mkdir(parents=True, exist_ok=True)
        destination = output / f"{record['fixture_id']}.json"
        destination.write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")
        print(destination)
        return 0
    raise TimeoutError(f"no matching {args.action} capture arrived within {args.wait_seconds}s")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--validate", nargs="+", metavar="PATH")
    parser.add_argument("--strict", action="store_true")
    parser.add_argument("--device-url", default="http://192.168.4.1")
    parser.add_argument("--sensor")
    parser.add_argument("--action", choices=sorted(ACTIONS))
    parser.add_argument("--output-dir", default="artifacts/phase-01/private")
    parser.add_argument("--firmware-sha")
    parser.add_argument("--wait-seconds", type=int, default=120)
    args = parser.parse_args()
    if args.validate:
        paths = fixture_paths(args.validate)
        if not paths:
            print("no JSON fixtures found", file=sys.stderr)
            return 2
        failures = 0
        for path in paths:
            try:
                errors = validate_fixture(load_fixture(path), strict=args.strict)
            except (OSError, ValueError, json.JSONDecodeError) as exc:
                errors = [str(exc)]
            if errors:
                failures += 1
                print(f"FAIL {path}: {'; '.join(errors)}")
            else:
                print(f"PASS {path}")
        return 1 if failures else 0
    if not args.sensor or not args.action:
        parser.error("--sensor and --action are required when collecting")
    try:
        return collect_one(args)
    except Exception as exc:  # noqa: BLE001 - CLI must report network/parse failures
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
