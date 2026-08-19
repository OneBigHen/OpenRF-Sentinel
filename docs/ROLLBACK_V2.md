# v2 rollback runbook

Rollback is a firmware-only recovery first. Preserve the current device state
and logs before changing it.

1. Stop physical transition testing and record the last live `/api/status`,
   `/api/radio`, `/api/rxslots`, and MQTT availability response.
2. Verify the private backup file and SHA-256 recorded before deployment.
3. Upload the previously accepted `firmware.bin` through
   `POST /api/system/ota`; do not restore LittleFS unless configuration or
   slot storage is itself damaged.
4. Wait for reboot and verify the old embedded build SHA, 345 MHz home profile,
   receiving state, MQTT reconnect, and all slot identities.
5. Use `POST /api/system/restore` only when a file-level restore is required.
   The endpoint validates the `.orfbackup` container and schedules a restart;
   read back all state after that restart.

If the Sentinel is unreachable because a full filesystem image removed its
saved Wi-Fi configuration, join its `OpenRF-Platform` setup AP (normally
`192.168.4.1`), save the known home Wi-Fi settings in the Setup page, then
retry the private backup restore once the Sentinel has a LAN address. Do not
upload `littlefs.bin` again as a recovery step.

Never treat an HTTP 200, accepted upload, or reboot alone as a successful
rollback. A rollback is complete only after live Sentinel and trusted MQTT
readback is healthy. Physical door behavior remains a separate acceptance
check.
