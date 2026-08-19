<p align="center">
  <img src="assets/openrf-platform-logo.svg" width="320" alt="OpenRF Sentinel Logo">
</p>

<h1 align="center">OpenRF Sentinel</h1>

<p align="center">
<strong>An ESP32 + CC1101 RF gateway that turns 345 MHz 2GIG/Honeywell door and window sensors into real Home Assistant entities — plus a full RAW RF learn/replay workbench for fans, gates, and other 300&ndash;928 MHz accessories.</strong>
</p>

<p align="center">
2GIG Security Sensors • RF Gateway • RF Analyzer • Home Assistant • MQTT • REST API • OTA
</p>

<p align="center">
Built on top of the open-source <a href="https://github.com/Krissz55555/OpenRF-Platform">OpenRF Platform</a> (MIT, © Kocsis Krisztián).
See <a href="#credits">Credits</a>.
</p>

---

OpenRF Sentinel targets ESP32 + CC1101 for deterministic 345 MHz 2GIG/Honeywell
door-sensor monitoring — CRC-validated observations only, stable per-sensor
identity, and a trust boundary so nothing untrusted can ever flip your
Home Assistant door state. Everything else on the radio (learning a fan
remote, replaying a gate code, a quick passive scan) runs as an explicit,
time-boxed, visible operation that always hands the receiver back to 345 MHz
door monitoring afterward. ESP8266 remains available as a legacy build where
its existing feature set is useful.

The project is designed around one simple principle:

> **Keep the platform stable while allowing RF protocols to evolve independently.**

---

# Screenshots

<table>
<tr>
<td width="50%">

**Dashboard** — live radio, WiFi, MQTT, and door-monitoring status at a glance.

<img src="assets/screenshots/dashboard.png" alt="Dashboard showing radio, WiFi, MQTT and door monitoring status">

</td>
<td width="50%">

**RF Lab** — pick a frequency, listen for a fan/gate/appliance remote once.
The 345 MHz door receiver pauses for exactly this window and **always
returns automatically** — the behavior this project is built around.

<img src="assets/screenshots/rf-lab-temporary-profile.png" alt="RF Lab temporary listening session for a non-door remote">

</td>
</tr>
<tr>
<td width="50%">

**RF Analyzer** — live decode of every accepted RF frame: protocol, encoding,
timing, quality, and pulse count, without saving or transmitting anything.

<img src="assets/screenshots/rf-analyzer.png" alt="RF Analyzer showing a live decoded 2GIG frame">

</td>
<td width="50%">

**Passive Discovery** — an explicit, bounded, receive-only scan across a
handful of common bands, with a visible restoration state before it reports
done.

<img src="assets/screenshots/passive-discovery.png" alt="Passive Discovery receive-only scan plan">

</td>
</tr>
</table>

---

# Quick Start

1. **Flash the firmware and filesystem.** Build with PlatformIO
   (`pio run -e esp32dev`) or use the prebuilt images via `serve/flash.html`
   (browser-based, no tools needed) — see [docs/DEPLOYMENT_V2.md](docs/DEPLOYMENT_V2.md).
2. **Connect to `OpenRF-Platform` Wi-Fi** (the device's own setup access
   point) and open `http://192.168.4.1/`.
3. **Set your WiFi and MQTT broker** under *Settings*, then let the device
   join your network. The setup AP turns itself off once it connects.
4. **Register each door sensor** under *Security Sensors*: press *Register
   this sensor*, then physically open or close the sensor twice (learn +
   verify). Home Assistant discovery publishes automatically on save.
5. **In Home Assistant**, the device and each registered sensor appear as
   separate MQTT devices immediately — contact, alarm, tamper, low-battery,
   signal strength, and last-seen entities, no YAML required.

Want clean, stable entity names for automations and a ready-made
"door-open" alert pattern? See the companion
**[openrf-sentinel-homeassistant](https://github.com/OneBigHen/openrf-sentinel-homeassistant)**
repo — it also covers a real gotcha: OpenRF's auto-generated entity IDs are
pinned to the *RX slot number*, not the sensor's name, so renaming a slot
never breaks an existing automation, but re-enrolling sensors into different
slot numbers will.

For fans, gates, and other 300–928 MHz accessories: open **RF Lab**, pick the
matching frequency preset, press one button on the remote once. OpenRF
pauses 345 MHz door monitoring only for that visible window and restores it
automatically when the capture ends or times out — the same bounded-operation
guarantee that protects door monitoring during a passive scan.

---

# Why OpenRF Sentinel?

Most RF gateway projects are built around a fixed collection of supported RF devices.

OpenRF Platform follows a different philosophy.

Instead of embedding protocol-specific logic throughout the firmware, the platform separates the RF infrastructure from protocol implementations. New RF protocols can be added as standalone decoder modules without modifying the gateway, MQTT layer, REST API or Home Assistant integration.

This architecture keeps the project clean, maintainable and scalable for future development.

---

# Why ESP8266?

ESP8266 is no longer the newest microcontroller, but millions of NodeMCU boards are still perfectly usable.

OpenRF Platform intentionally gives these devices a second life.

For RF gateway applications, ESP8266 still provides excellent performance while remaining inexpensive, reliable and widely available.

---

# Features

## RF Gateway

- Learn unknown RF signals
- Replay RAW transmissions
- 30 persistent RAW TX slots
- Protocol-independent signal storage
- Named, frequency-aware control for fan, fireplace, outlet, gate, and other RF accessories
- Supported CC1101 bands: 300–348, 387–464, and 779–928 MHz
- Beginner RF Lab with explicit, timed capture sessions
- Beginner Passive Discovery with a curated, receive-only CC1101 scan (maximum
  five frequencies and 60 seconds total) that reports quiet, unknown, and
  candidate evidence before returning to 345 MHz
- Optional host SDR companion for wideband RTL-SDR-style discovery,
  `rtl_433` JSON evidence, and MQTT/Home Assistant linking

## RF Receiver

- Native protocol decoding
- Universal RX Slots
- Stable decoded RF events
- MQTT publishing
- Home Assistant event generation

## RF Analyzer

Integrated RF Analyzer featuring:

- RSSI measurement
- Frequency information
- Pulse timing analysis
- Pulse statistics
- Pulse classification
- Base pulse estimation
- Bitstream visualization
- RAW export
- Unknown protocol analysis

## Home Assistant

- Native MQTT Discovery
- Binary Sensor support
- Automatic entity creation
- Automation-friendly RF events
- Visible RF profile, door-monitoring availability, temporary-operation countdown, and last-operation result

> **Entity IDs are pinned to the RX slot number, not the sensor name.** Home
> Assistant derives an entity's permanent `entity_id` from whatever name a
> slot had the *first* time that slot was ever enrolled; renaming the slot
> later only changes the friendly display name. If you delete and re-enroll
> sensors into different slot numbers than before, existing automations can
> end up pointed at the wrong physical door. See
> [openrf-sentinel-homeassistant](https://github.com/OneBigHen/openrf-sentinel-homeassistant)
> for a bridging pattern that keeps automation-facing entity names stable
> across re-enrollment.

## Web Interface

- Dashboard
- RF Learn
- TX Slots
- RX Slots
- RF Analyzer
- RF Lab: plain-language frequency presets, bounded capture, and honest CC1101/RTL-SDR limits
- Passive Discovery: explicit narrowband scan with a visible restoration state
- Settings
- System
- OTA Update

## Management authentication

The web UI and every REST endpoint require HTTP Basic Authentication. On the
first boot after a missing or invalid configuration token, the firmware
generates a 32-byte hardware-RNG-backed token and prints it once to the serial
operator console. Use username `admin` and store the token securely; it is not
returned by the status or configuration APIs. The setup AP does not bypass
authentication. Plain HTTP still requires an isolated management network or a
protected transport boundary.

Management uploads are bounded by the inactive app partition, the LittleFS
partition, or 64 KiB for individual UI files. Firmware watchdog suspension is
limited to individual flash operations; a stalled multipart request cannot
disable the loop watchdog for its full lifetime.

## System Features

- OTA firmware updates
- Backup / Restore
- LittleFS configuration storage
- REST API
- Access Point setup
- Wi-Fi Station mode

---

# Supported Hardware

| Hardware | Status |
|----------|--------|
| ESP8266 NodeMCU V2 | ✅ Supported |
| ESP-12E | ✅ Supported |
| CC1101 | ✅ Supported |
| ESP32 Dev Module | ✅ Supported |
| SX127x | 🚧 Planned |
| SX126x | 🚧 Planned |

---

# Reference Wiring

| CC1101 | ESP8266 |
|---------|----------|
| VCC | 3V3 |
| GND | GND |
| SCK | GPIO14 (D5) |
| MISO | GPIO12 (D6) |
| MOSI | GPIO13 (D7) |
| CSN | GPIO15 (D8) |
| GDO0 | GPIO4 (D2) |
| GDO2 | Not connected |

> **Note:** Only the **GDO0** interrupt pin is used. GDO2 is intentionally left unconnected.

---

# Architecture

```text
               RF Signal
                   │
                   ▼
             Noise Gate
                   │
                   ▼
          Protocol Decoder
                   │
                   ▼
          DecodedRFEvent
                   │
                   ▼
          Universal RX Slot
              │           │
              ▼           ▼
            MQTT   Home Assistant
```

Unlike traditional RAW matching systems, OpenRF Platform performs RF reception using decoded protocol information, resulting in more reliable automation events and easier protocol expansion.

---

# Radio safety model

The hub boots and normally stays on the **345 MHz 2GIG home profile** so
enrolled door sensors remain monitored. A fan, fireplace, television accessory,
or other RF action is a temporary operation: it gets one bounded radio lease,
then the firmware restores and verifies the 345 MHz receiver. A command is not
reported successful if the requested transmission worked but home monitoring
did not return.

The CC1101 is a tuned narrowband transceiver. OpenRF can provide useful pulse
timing, RSSI, and raw evidence across its supported bands, but it is not a
wideband RTL-SDR: it does not capture IQ, display a full spectrum waterfall, or
listen to 345 and 433 MHz simultaneously. IR remotes, rolling-code systems,
encrypted protocols, and unknown modulation remain inspect-only until a
protocol-specific implementation exists.

The optional host SDR companion is the wideband boundary. It provides
receive-only `rtl_433`/`rtl_power` scans plus bounded `rtl_sdr` unsigned-I/Q
capture artifacts through `/api/v1/captures`; those artifacts can be opened in
SDR++, GNU Radio, or URH. The service remains useful without a USB dongle and
reports missing hardware instead of fabricating detections.

# RAW Transmission

```text
RF Learn
    │
    ▼
Preview
    │
    ▼
Save to TX Slot
    │
    ▼
Replay
```

RAW Learn stores the complete pulse sequence exactly as received.

No protocol knowledge is required to save or replay a transmission.

> Some receivers marketed as rolling-code systems may still respond to RAW replay depending on their implementation. Rolling-code compatibility is **not guaranteed**.

---

# Supported Protocols

Current native decoder support includes:

- EV1527
- HS1527
- Princeton
- PT2262 / PT2272 style protocols

The decoder framework is modular and designed for future protocol extensions.

---

# REST API

The REST API is considered stable and version-independent.

Current endpoint groups include:

- System
- Radio
- RF Learn
- TX Slots
- RX Slots
- RF Analyzer
- RF profiles and bounded generic capture (`/api/rf/profiles`, `/api/rf/capture`)
- Bounded passive discovery (`/api/rf/scan`)
- Settings
- OTA
- Backup / Restore

The Web Interface uses the same JSON API internally.

---

# MQTT & Home Assistant

OpenRF Platform integrates directly with Home Assistant using MQTT Discovery.

Features include:

- Automatic entity creation
- Binary Sensor events
- TX Slot control
- Automation triggers
- Repeat lockout protection
- Passive-discovery state and result entities
- Optional host SDR companion discovery entities when a host RTL-SDR is present

## Wideband companion

The ESP32 CC1101 remains the authoritative 345 MHz door receiver. The optional
`host/sdr_companion` service runs on your own host machine for capabilities the CC1101 cannot
provide: bounded wideband scans, `rtl_433` protocol evidence, JSONL history,
raw I/Q capture artifacts, and MQTT discovery for health, scan, and capture
status. It is receive-only, requires an explicit scan or capture request, and
degrades to a clear “tool unavailable” state rather than pretending that a
CC1101 is an RTL-SDR.

---

# Project History

| Version | Milestone |
|----------|-----------|
| v0.2.x | RAW Learn & Replay |
| v0.3.x | MQTT & Home Assistant Discovery |
| v0.4.x | Stability & Memory Improvements |
| v0.5.x | OTA & Backup / Restore |
| v0.6.x | RX Slots & WebUI |
| v0.7.x | Native Decoder Framework & Universal Decoder API |
| v0.8.x | RF Analyzer & Optimized Decoder Core |
| **v1.0.0** | **First Stable Release as OpenRF Platform** |
| **v2.0.0** | **OpenRF Sentinel: 345 MHz 2GIG/Honeywell security-sensor decoder, persistent RX-slot enrollment, Sentinel trust boundary, bounded temporary RF operations, hardened auth/OTA** |

Detailed development history is available in the **docs/** directory.

---

# Design Philosophy

OpenRF Platform is **not** intended to support every RF protocol.

Its primary goal is to provide a stable, well-documented and modular RF platform.

New RF protocols should be implemented as independent decoder modules without modifying the gateway, REST API, MQTT infrastructure or Home Assistant integration.

Keeping the platform stable while allowing protocol support to grow has been the project's guiding principle from the beginning.

---

# Roadmap

Planned future development includes:

- Native ESP32 support
- SX127x support
- SX126x support
- Additional protocol modules
- Community decoder contributions
- Enhanced RF Analyzer
- Extended REST API

---

# Documentation

Additional technical documentation is available in the **docs/** directory, including architecture notes, development history and implementation details.

---

# Responsible Use

OpenRF Platform is intended for legitimate RF experimentation, interoperability and home automation.

This project is designed to help users analyze, learn from and control RF devices that they own or are explicitly authorized to test.

Please use OpenRF Platform responsibly.

Do **not** use this software to:

- Control devices that you do not own or do not have permission to operate.
- Bypass or defeat security mechanisms.
- Interfere with radio communications or other users.
- Operate outside the radio regulations applicable in your country.

RAW signal learning and replay are provided for compatibility testing, research and interoperability with supported devices. Some rolling-code receivers may respond to RAW replay depending on their implementation, but OpenRF Platform is **not** intended to circumvent rolling-code security systems.

The authors assume no responsibility for misuse of this software. Users are solely responsible for ensuring compliance with all applicable laws, regulations and radio frequency requirements.

---

# License

This project is released under the **MIT License**.

See the [LICENSE](LICENSE) file for details.

---

# Credits

**OpenRF Platform** was created and is maintained by **Krisztián Kocsis**
([Krissz55555/OpenRF-Platform](https://github.com/Krissz55555/OpenRF-Platform)),
with architecture, design discussions and documentation support by
**ChatGPT (OpenAI)**.

**OpenRF Sentinel** is a public snapshot of a production fork built on top of
that project, adding the 345 MHz 2GIG/Honeywell security-sensor decoder,
persistent RX-slot enrollment, the Sentinel trust boundary, bounded
temporary RF operations, and a hardened web/API/OTA layer, developed with
Claude (Anthropic).

Both projects are MIT licensed — see [LICENSE](LICENSE).

---

<p align="center">
⭐ If you find this useful, consider starring both repos on GitHub.
</p>
