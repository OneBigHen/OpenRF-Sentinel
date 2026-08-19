# OpenRF dependency and license inventory

`VERSION` is the product version source. Firmware and host Explorer artifacts
are built from the same source SHA.

| Component | Pinned version | Role | License / provenance |
|---|---:|---|---|
| PlatformIO CLI | 6.1.19 | Reproducible build runner | Apache-2.0; PyPI |
| `espressif32` | 7.0.1 | ESP32 platform/toolchain | Apache-2.0; PlatformIO registry |
| `espressif8266` | 4.2.1 | Legacy ESP8266 build | Apache-2.0; PlatformIO registry |
| RadioLib | 7.7.1 | CC1101 driver | MIT |
| PubSubClient | 2.8.0 | Sentinel MQTT client | MIT |
| ArduinoJson | 7.4.3 | Sentinel JSON encoding | MIT |
| Python standard library | host runtime | Explorer HTTP, SQLite, MQTT, ZIP/checksum tooling | Python Software Foundation License |
| `rtl_433` | host-installed | Optional receive-only decoder | GPL-2.0-or-later; external executable, not copied into this repository |
| `rtl_power` / `rtl_sdr` | host-installed | Optional spectrum and bounded IQ capture | GPL-2.0-or-later; external executables |

The PlatformIO and library versions above are pinned in `platformio.ini`.
The release artifact generator records SHA-256 checksums for firmware,
LittleFS, Explorer, and its manifest. Host-installed SDR tools remain runtime
dependencies and are reported as capabilities rather than bundled.
