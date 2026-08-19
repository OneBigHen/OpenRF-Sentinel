# OpenRF domain context

OpenRF is a single-radio RF hub. Its normal, safety-sensitive job is listening
for the enrolled 2GIG door sensors on 345 MHz. Other RF work is temporary,
explicit, and bounded; it must not silently change the home monitoring mode.

## Shared language

- **Home profile**: the 345 MHz 2GIG receive configuration used for normal door
  monitoring.
- **Temporary RF operation**: an explicit capture, learn, or transmit job that
  owns the radio for a bounded time and returns to the home profile.
- **TX slot**: a named, persisted raw pulse recipe with its source frequency,
  used for an explicit replay request.
- **RX slot**: a named, persisted decoded 2GIG sensor identity and its latest
  contact/security state.
- **Evidence capsule**: a captured waveform together with frequency, timing,
  RSSI, and analysis context. Evidence is not trusted or replayable merely
  because it was captured.
- **Profile Atlas**: a user-selected list of narrowband frequency sessions.
  It is not background frequency hopping or an always-on spectrum scanner.

The CC1101 provides a useful beginner-friendly narrowband RF workbench, not a
drop-in RTL-SDR spectrum analyzer. Unknown protocols, rolling codes, and
encrypted/secure remotes remain inspect-only until a protocol-specific,
deliberate implementation exists.
