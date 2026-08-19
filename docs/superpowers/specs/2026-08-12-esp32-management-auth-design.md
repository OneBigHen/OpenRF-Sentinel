# ESP32 Management Authentication Design

## Context

The production security review found that the ESP32 WebServer registers RF
transmit, enrollment, configuration, backup, OTA, filesystem, and UI-write
routes without an authentication decision. The existing browser UI calls those
routes directly and the existing configuration schema has no management
credential. The 345 MHz Sentinel loop must remain independent from this work.

## Decision

Add a device-local management token and use the Arduino WebServer's HTTP Basic
Auth challenge for the existing `admin` username. On first boot, generate a
hardware-RNG-backed 32-byte hexadecimal token, persist it in the existing
LittleFS configuration, and print it once to the serial operator console. A
legacy configuration without a token is migrated before the server starts.

Every firmware-served page, API endpoint, and multipart upload callback requires
the token. There is no setup-AP, local-network, HTTP method, or confirmation
string bypass. The browser's native Basic Auth prompt preserves the current UI
fetch calls and avoids adding a session store or cookie/CSRF protocol.

If token persistence fails, the generated in-memory token still protects the
current boot and the serial log reports that persistence failed; no token is
returned through HTTP. The token is never included in status/config JSON or
MQTT. Backups remain sensitive and continue to require authenticated download.

Plain HTTP is retained for this compatibility slice and remains a separate
deployment finding: production deployment must use an isolated management
network or a protected transport boundary. Authentication does not make
plaintext HTTP safe on an untrusted network.

## Boundaries and invariants

- `src/web_auth.cpp` owns token generation, constant-time token comparison, and
  the pure route-policy seam used by host tests.
- `src/config.cpp` owns persistence and migration of `web_token`; it does not
  decide route access.
- `src/web.cpp` performs one shared auth check before every page/API handler and
  upload callback; handlers retain their existing behavior.
- `src/main.cpp` keeps token initialization before `webBegin()` and after
  LittleFS mount/config load.
- `Radio.loop()`, `rxSlotsLoop()`, scan policy, MQTT payloads, and trusted door
  state are unchanged.
- Unauthenticated requests receive `401` with a Basic Auth challenge and do
  not reach a privileged handler.

## Testing and evidence

The host seam tests route classification, token equality/inequality, token
length/format, and that upload/system paths are protected. The firmware build
must pass for `esp32dev` and the legacy `nodemcuv2` environment. Browser API
calls are intentionally unchanged because the browser handles the native
challenge. Live HTTP challenge/readback and serial token provisioning remain
hardware-gated until an authorized flash/serial path is available.
