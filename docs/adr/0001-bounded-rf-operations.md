# ADR 0001: Keep the home receiver authoritative

## Status

Accepted

## Decision

OpenRF always boots and normally remains on the 345 MHz 2GIG receive profile.
Every non-home capture or transmission is an explicit bounded operation. The
operation must be refused while another operation owns the radio, must have a
deadline, and must finish through one restoration path. A command is reported
successful only when the requested RF work and return to the verified 345 MHz
receive state both succeed.

Generic RF support is narrowband and profile-based. The firmware may offer
friendly presets and user-selected frequencies within the CC1101 operating
range. A user may explicitly start one bounded passive scan over a small
curated list, but the scan is never an automatic background task and it must
restore the verified home profile before it can finish. The firmware does not
pretend to provide RTL-SDR-wide spectrum visibility.

Wideband discovery belongs to an optional host companion. The companion may
use a real RTL-SDR and tools such as `rtl_433`, but it remains receive-only and
bounded, publishes evidence rather than unverified device identities, and has
no authority to suspend the ESP32's 345 MHz door receiver.

## Consequences

- Fan, fireplace, television, and other raw/OOK slot commands share one safe
  dispatch path instead of each implementing profile switching.
- Home Assistant can show whether door monitoring is actually available,
  temporarily paused, restoring, or degraded.
- Captures can be saved as evidence and named slots, but promotion to replay is
  an explicit user action.
- Passive scans have explicit frequency, dwell, and total-duration limits;
  345 MHz requires deliberate opt-in and the UI makes the monitoring gap
  visible.
- The single CC1101 has an honest monitoring gap during a temporary operation;
  the gap and restoration result are observable.
