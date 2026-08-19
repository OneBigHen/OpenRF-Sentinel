# OpenRF v2 production acceptance

## Software evidence complete

- deterministic 345 MHz 2GIG raw/semantic contract and authoritative state
  engine;
- bounded home-profile lease and restoration diagnostics;
- retained MQTT/HA unknown-versus-confirmed contract;
- receive-only Explorer scheduler, durable catalog, fingerprints, scoring, AI
  boundary, and Observatory UI;
- reproducible version/build/secret/source gates and deployment rollback docs;
- host tests, ESP32 build, browser QA, fixture parser, and bounded chaos smoke;
- release firmware, LittleFS, Explorer, manifest, and SHA-256 checksums.

## Release blockers

| Gate | Evidence required | Current decision |
|---|---|---|
| Phase 01 corpus | Labeled open/close/heartbeat/noise evidence for Back, Side, Front | BLOCKED |
| Sentinel deployment | Restored live build SHA, radio profile, slots, MQTT and HA after migration | BLOCKED; firmware and controlled recovery filesystem readback passed, LAN/DHCP, MQTT/HA, backup restore, and rollback pending |
| Trusted state | Physical transitions reconcile with MQTT/HA state and event topics | BLOCKED |
| Recovery | Wi-Fi/MQTT reconnect, reboot retention, backup restore and rollback | BLOCKED |
| Soak | Long-duration RF/resource stability with transition counts | BLOCKED |
| Security | Local Strix review with a configured local model | INCONCLUSIVE |
| Hosted release gate | Green hosted CI and branch protection | HOSTED CI PASS; branch protection UNVERIFIED (private-plan HTTP 403) |

Side Door can be used as the one provisional development fixture. It cannot
close the three-door production gate by itself.
