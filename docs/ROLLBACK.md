# Production rollback

This is the canonical entry point for rollback. Follow the detailed sequence
in [ROLLBACK_V2.md](ROLLBACK_V2.md).

Rollback is firmware-only first: upload the previously accepted `firmware.bin`
through `POST /api/system/ota`, wait for reboot, then verify the old build SHA,
345 MHz home profile, radio diagnostics, persisted slots, MQTT reconnect, and
trusted HA state. Do not replace LittleFS unless configuration storage is
known to be damaged and a private backup plus recovery path are available.

An accepted upload, HTTP 200, or reboot is not proof of rollback. Physical
door transitions and end-to-end MQTT/HA behavior remain separate acceptance
checks.
