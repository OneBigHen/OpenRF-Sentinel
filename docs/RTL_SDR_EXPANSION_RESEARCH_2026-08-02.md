# OpenRF-ESP32: RTL-SDR-like passive discovery research

**Date:** 2026-08-02

**Scope:** research baseline plus the receive-only implementation now deployed on
OpenRF and Toytime. The implementation does not transmit from discovery mode,
replay unknown captures, or claim that an RTL-SDR is physically attached when it
is not.

## Short answer

OpenRF should not try to turn the CC1101 into an RTL-SDR. Keep the ESP32+CC1101 as the low-power, known-band, protocol-aware gateway, and add an optional **host-side passive SDR companion** for wideband discovery and difficult decoding. The companion can use RTL-SDR through `librtlsdr`, `rtl_433` for supported ISM protocols, SoapySDR for device abstraction, SDR++ for a beginner waterfall, GNU Radio for custom DSP, and URH for offline protocol investigation.

The useful boundary is:

```text
CC1101/OpenRF: targeted monitor -> pulse/RSSI evidence -> trusted local events
USB SDR/host: wideband I/Q -> waterfall/recording -> software decode/research
                                      \-> MQTT -> Home Assistant
```

## What the hardware can honestly do

| Capability | CC1101 in OpenRF | Typical RTL-SDR USB receiver |
|---|---|---|
| RF coverage | Three disjoint ranges: 300–348, 387–464, and 779–928 MHz | Model/tuner-dependent; an R820T/R820T2/R860 class device is commonly specified around 24–1766 MHz |
| Instantaneous view | One tuned, filtered channel at a time; scanning means stepping through a list | Host receives a contiguous stream of raw 8-bit I/Q samples, typically around 2.4–2.56 MS/s without relying on the unstable upper rate |
| Signal representation | Hardware AGC/filtering/demodulation; RSSI, carrier sense, packet data, or asynchronous demodulated bits | Raw I/Q for software demodulation, waterfall display, recording, and re-processing |
| Modulation focus | 2-FSK, 4-FSK, GFSK, MSK, OOK, and ASK shaping; 0.6–600 kbps data-rate range | Modulation is selected/implemented by host software; not restricted to CC1101's demodulator set |
| Power/role | Low-power sub-GHz transceiver; useful for continuous home monitoring and eventual authorized TX | Receive-only USB peripheral; needs a computer/SBC and sustained USB/CPU/storage capacity |

The CC1101 datasheet describes a low-IF receiver whose I/Q signals are digitized internally, followed by AGC, channel filtering, demodulation, and synchronization; its exposed asynchronous mode is a raw **demodulated bit** stream, not an external I/Q stream. It also exposes RSSI in dBm at 0.5 dB resolution and carrier-sense functions. This is enough for bounded presence/pulse discovery, not a full-spectrum waterfall. Sources: [TI CC1101 product page](https://www.ti.com/product/CC1101), [CC1101 datasheet](https://www.ti.com/lit/ds/symlink/cc1101.pdf).

The Osmocom `rtl-sdr` project turns an RTL2832-based DVB dongle into an SDR receiver and exposes host APIs for tuning and reading samples: [Osmocom rtl-sdr mirror](https://github.com/osmocom/rtl-sdr), [rtl-sdr API header](https://github.com/osmocom/rtl-sdr/blob/master/include/rtl-sdr.h). The exact range and stable sample rate vary by dongle; the representative figures above are documented by [RTL-SDR Blog's technical comparison](https://www.rtl-sdr.com/tag/applications-2/). Treat them as typical-device planning values, not a guarantee for every USB stick.

## Recommended beginner UX

Add a clearly separate **Passive Discovery** page/mode:

1. **Choose a goal:** “Find a nearby signal,” “Watch a known band,” or “Decode a supported sensor.” Default to receive-only.
2. **Choose a plain-language preset:** e.g. “315 MHz,” “345 MHz,” “433.92 MHz,” “868 MHz,” or “915 MHz,” with the local regulatory-region warning shown beside every preset. For CC1101, show “one channel at a time”; for USB SDR, show “wideband view.”
3. **Run a bounded session:** 15/30/120 seconds, explicit start/stop, and a visible “home monitoring gap” warning if the single CC1101 is temporarily retuned. Prefer a host SDR for discovery when continuous OpenRF monitoring matters.
4. **Show evidence, not guesses:** frequency, dwell time, noise floor, RSSI/peak level, pulse timing, modulation hypothesis, repeat count, decoder name/version, and a confidence/status label: `known`, `candidate`, `unknown`, or `rejected`.
5. **One-click next step:** “Decode with rtl_433,” “Save I/Q,” “Open in URH,” or “Open GNU Radio flowgraph.” Never silently turn an unknown capture into a Home Assistant entity.
6. **Promote only deliberately:** a user can promote a verified decoder result to an MQTT event/sensor after the protocol, identity, and repeat behavior are understood. Raw capture storage and TX/replay slots remain separate.

For a novice, the explanation should be explicit: “A signal was detected” is not the same as “a device was identified,” and “a payload decoded” is not the same as “it is safe or authorized to automate.”

## Phased architecture

### Phase 1 — Safe CC1101 discovery inside the existing firmware

- Preserve the existing authoritative home receiver and bounded-radio lease model.
- Add a receive-only scan session over a curated, region-aware frequency list. At each frequency collect RSSI/carrier-sense occupancy, pulse timing, candidate count, and a short evidence record; do not claim spectrum-wide coverage.
- Reuse the existing analyzer and decoder boundaries. Keep `candidate` evidence separate from accepted protocol events, and require CRC/repetition/identity checks before MQTT or Home Assistant promotion.
- Publish small JSON summaries only; do not stream raw captures continuously over MQTT. Add a local HTTP download for evidence if needed.

### Phase 2 — Optional host companion for real wideband discovery

- A local service owns one or more USB SDRs and exposes a narrow API such as `capabilities`, `scan`, `capture`, `decode`, and `health`.
- Use `librtlsdr` directly for the first supported dongle. Add [SoapySDR](https://github.com/pothosware/SoapySDR) when multiple SDR backends matter; its API covers device enumeration, frequency, sample rate, bandwidth, gain, and RX sample streams.
- Use [SDR++](https://www.sdrpp.org/) as the approachable interactive waterfall/recording tool. It is explicitly designed as a cross-platform, open-source, simple SDR application.
- Use [GNU Radio](https://www.gnuradio.org/) for expert/custom flowgraphs: source -> DSP blocks -> sink/decoder. Keep this on the host, not in ESP32 firmware.

### Phase 3 — Decode and evidence pipeline

- Run [rtl_433](https://github.com/merbanan/rtl_433) against the USB SDR for its supported 315/345/433/868/915 MHz device protocols. It supports JSON, signal saving, pulse analysis, frequency hopping, and MQTT output.
- Send decoded results through a normalizer that preserves `source`, `frequency_hz`, `protocol`, `model`, `device_id`, `event_type`, `timestamp`, `rssi`, `raw_capture_id`, `decoder_version`, and `confidence`.
- For unknown signals, save I/Q and metadata, then use [URH](https://github.com/jopohl/urh) for offline demodulation/bit and field analysis. Use GNU Radio when a custom demodulator is required. URH's fuzzing/simulation features are out of scope for this passive design.
- A decoder should be promoted into OpenRF only after a protocol description, fixture captures, negative tests, identity rules, and a clear authorized use case exist.

### Phase 4 — Home Assistant/MQTT linking

- Use Home Assistant MQTT discovery with stable `unique_id` values and a shared device identifier. Publish discovery configuration retained, or republish it when Home Assistant publishes its birth message on `homeassistant/status`; publish a retained/appropriate availability state with MQTT birth/LWT behavior. Source: [Home Assistant MQTT integration](https://www.home-assistant.io/integrations/mqtt/).
- Model stateless detections as an MQTT event or device trigger, not a binary sensor. Use a binary sensor for a persistent contact/open state, and sensors for RSSI, last-seen age, frequency, decoder quality, and bridge health. Sources: [MQTT event](https://www.home-assistant.io/integrations/event.mqtt), [MQTT device trigger](https://www.home-assistant.io/integrations/device_trigger.mqtt), [MQTT binary sensor](https://www.home-assistant.io/integrations/binary_sensor.mqtt/), [MQTT sensor](https://www.home-assistant.io/integrations/sensor.mqtt/).
- Keep discovery, evidence, and trusted events on separate topic families, for example `openrf/<node>/discovery/...`, `openrf/<node>/evidence/...`, and `openrf/<node>/events/...`. Do not put broker usernames, passwords, tokens, or captured private payloads in source, logs, or documentation.

## Legal and safety boundaries

- **Passive by default:** discovery mode must not transmit, replay, enroll, fuzz, or simulate. Receive only signals the operator is authorized to observe; do not attempt to decode private, encrypted, access-control, safety, medical, or emergency communications merely because they are technically receivable. Local privacy and interception laws vary; this note is not legal advice.
- **Frequency is not permission:** the CC1101's tuning ranges are hardware limits, not a license or an indication that every sub-band is legal everywhere. Apply the operator's country/region rules and the applicable allocation, power, bandwidth, duty-cycle, antenna, and equipment-authorization requirements.
- **United States baseline:** 47 CFR 15.1 describes the conditions for unlicensed Part 15 operation; 47 CFR 15.5 requires no harmful interference, acceptance of interference, and cessation when the FCC directs that harmful interference is occurring. Sources: [47 CFR 15.1](https://www.ecfr.gov/current/title-47/chapter-I/subchapter-A/part-15/subpart-A/section-15.1), [47 CFR 15.5](https://www.ecfr.gov/current/title-47/chapter-I/subchapter-A/part-15/subpart-A/section-15.5). Other jurisdictions require their own regulator's rules.
- **TX remains a separate, gated feature:** no automatic “send what was found.” Any future authorized transmission needs region-specific profiles, power/duty-cycle limits, deliberate user action, interlocks, and a documented test fixture. A TI statement that the CC1101 is suitable for systems targeting FCC/ETSI compliance is not equipment authorization for an assembled OpenRF device.
- **Protect hardware:** respect the CC1101 absolute maximum RF input level (+10 dBm in the datasheet), use appropriate antennas/filters/attenuation, avoid connecting a transmitter into the receiver, and treat RF connectors and boards as ESD-sensitive. Do not use a bias tee or powered antenna without verifying the dongle, antenna, and feed path.

## Primary source index

- [TI CC1101 product page](https://www.ti.com/product/CC1101) and [datasheet](https://www.ti.com/lit/ds/symlink/cc1101.pdf)
- [Osmocom rtl-sdr](https://github.com/osmocom/rtl-sdr) and [API header](https://github.com/osmocom/rtl-sdr/blob/master/include/rtl-sdr.h)
- [RTL-SDR Blog technical comparison](https://www.rtl-sdr.com/tag/applications-2/)
- [rtl_433 official repository and README](https://github.com/merbanan/rtl_433)
- [GNU Radio flowgraph documentation](https://wiki.gnuradio.org/index.php/Handling_Flowgraphs)
- [SoapySDR official repository](https://github.com/pothosware/SoapySDR) and [API reference](https://pothosware.github.io/SoapySDR/doxygen/latest/Device_8h.html)
- [SDR++ official site](https://www.sdrpp.org/) and [repository](https://github.com/AlexandreRouma/SDRPlusPlus)
- [URH official repository](https://github.com/jopohl/urh)
- [Home Assistant MQTT integration](https://www.home-assistant.io/integrations/mqtt/), [MQTT event](https://www.home-assistant.io/integrations/event.mqtt), [device trigger](https://www.home-assistant.io/integrations/device_trigger.mqtt), [binary sensor](https://www.home-assistant.io/integrations/binary_sensor.mqtt/), and [sensor](https://www.home-assistant.io/integrations/sensor.mqtt/)
- [47 CFR 15.1](https://www.ecfr.gov/current/title-47/chapter-I/subchapter-A/part-15/subpart-A/section-15.1) and [47 CFR 15.5](https://www.ecfr.gov/current/title-47/chapter-I/subchapter-A/part-15/subpart-A/section-15.5)
