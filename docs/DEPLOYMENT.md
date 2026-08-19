# Production deployment

This is the canonical entry point for deployment. The complete Sentinel
runbook is in [DEPLOYMENT_V2.md](DEPLOYMENT_V2.md); Explorer is deployed
separately with the systemd template at
`host/sdr_companion/openrf-sdr-companion.service.template`.

## Required order

1. Verify the exact clean source SHA, firmware checksum, and private Sentinel
   backup before touching hardware.
2. Read `/api/status`, `/api/radio`, `/api/rxslots`, and `/api/mqtt` from the
   intended Sentinel.
3. Upload `firmware.bin` only through `POST /api/system/ota`. Never upload the
   full LittleFS image during a normal firmware release; it replaces Wi-Fi,
   MQTT, and enrollment storage.
4. After reboot, read back build SHA, 345 MHz `2gig_345`, CC1101 diagnostics,
   all slots, and MQTT availability before any physical transition test.
5. Install and start Explorer independently. Its health must distinguish tool
   presence from verified USB SDR hardware, and its MQTT namespace must remain
   separate from Sentinel.

If the Sentinel is on its setup AP after a filesystem migration, use the
recovery steps in [DEPLOYMENT_V2.md](DEPLOYMENT_V2.md) and restore the private
`.orfbackup` before firmware-only OTA.
