# v2 deployment runbook

This runbook is for the ESP32 Sentinel only. Explorer can be deployed
independently because it uses a separate receive-only SDR boundary.

## Preflight

1. Confirm the target is the intended Sentinel and read `/api/status`,
   `/api/radio`, `/api/rxslots`, and `/api/mqtt` (or the equivalent live API
   views) before changing anything.
2. Download `GET /api/system/backup` to private storage outside this
   repository. Record its SHA-256 and keep credentials private.
3. Confirm the target reports the expected CC1101, 345 MHz `2gig_345` home
   profile, receiving state, and enrolled slot identities.
4. Compare the firmware artifact SHA and embedded build SHA with the release
   manifest. Do not upload an artifact built from a dirty or unknown source.

## Firmware-only OTA

Use `POST /api/system/ota` as a multipart upload of the PlatformIO
`firmware.bin`. This writes `U_FLASH`; it does not replace LittleFS. Do not use
the filesystem upload endpoint for a firmware-only deployment. A full
`littlefs.bin` upload is migration-destructive: it replaces `/config.json` and
enrollment files. Use the multipart `/api/system/ui?path=...` endpoint for
individual UI files. The full filesystem endpoint also requires the explicit
query `?confirm=replace-config`; use it only after a private backup exists and
a recovery path is already connected.

After the scheduled restart, wait for the device to return before judging the
deployment. Read back firmware version/build SHA, radio diagnostics, RX slots,
MQTT availability, and the retained unknown/confirmed state contract. Exercise
the authorized physical transitions only after those readbacks are healthy.

The management UI/API uses HTTP Basic Authentication. Capture the generated
token from the operator serial console during first boot and store it outside
the repository; username is `admin`. No setup-AP or confirmation-string path
bypasses authentication. Plain HTTP must remain on an isolated management
network or behind an equivalent protected transport boundary.

The firmware rejects multipart chunks that would exceed the inactive app or
LittleFS partition. Individual UI files are capped at 64 KiB, and the raw UI
endpoint applies the same cap. OTA watchdog suspension is scoped to bounded
flash operations rather than the entire client upload. Backups include both
the generic RF slots and the enrolled 2GIG RX slots.

## Recovery after an accidental or deliberate filesystem migration

If a full `littlefs.bin` upload replaced the saved configuration, the Sentinel
starts its setup access point (`OpenRF-Platform`, normally `192.168.4.1`). A
Wi-Fi-capable operator must join that network and use the Setup page to save
only the known home Wi-Fi settings. Do not re-enroll doors while recovering.

After the Sentinel reconnects to the LAN, restore the private pre-migration
backup and wait for the scheduled restart:

```bash
curl --http1.0 --fail \
  -u "admin:${OPENRF_WEB_TOKEN}" \
  -F 'file=@/private/path/OpenRF-Platform-backup.orfbackup' \
  http://<sentinel-ip>/api/system/restore
```

The backup remains private because it contains Wi-Fi, MQTT, and enrollment
data. Read back `/api/status`, `/api/radio`, `/api/rxslots`, and `/api/mqtt`
after the restart before resuming physical validation.

The current Side Door-only continuation is a development path. It may validate
software behavior with one fixture, but it cannot promote the release gate for
Back Door, Side Door, or Front Door.
