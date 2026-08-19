# OpenRF SDR Companion

This package is a small, local, receive-only HTTP service for an optional USB
SDR. It uses Python's standard library only. It is deliberately useful without
hardware: the service starts when one or more of the RTL-SDR tools are missing
and reports the missing capability in `/api/v1/health`
and `/api/v1/capabilities`.

The service never transmits, replays, enrolls, or accepts arbitrary command
arguments. `rtl_433` is preferred for JSON decoder output; `rtl_power` is the
fallback for spectrum evidence; and `rtl_sdr` provides a bounded raw unsigned
8-bit interleaved I/Q capture artifact. `rtl_tcp` is reported for tool
availability and health only and is never treated as a decoder. Tool presence
alone is degraded health; an actual successful bounded run is required before
USB SDR hardware is reported as verified.

Open the root URL for the beginner console. It explains the receive-only
workflow, starts bounded scans/captures, shows saved sessions, and links to
JSONL evidence or raw I/Q downloads.

## Run locally

Run from the host package directory so the module is importable:

```bash
cd /path/to/OpenRF-ESP32/host
python3 -m sdr_companion
```

The default listener is `127.0.0.1:8787`. Evidence is written as one JSON
object per line under `~/.local/state/openrf-sdr-companion/evidence/`, one file
per session. A scan that has no usable backend becomes a failed session with a
plain explanation; it does not take the HTTP service down.

## HTTP API

All scan requests are bounded to 1–60 seconds, allow at most five curated
frequencies, and permit only one active session. The default request is a
10-second scan at 315, 345, 433.92, 868.3, and 915 MHz. Raw I/Q captures are
single-frequency, 1–30 seconds, use bounded sample rates, and are capped at
64 MiB per artifact.

```text
GET  /api/v1/capabilities
GET  /api/v1/health
GET  /api/v1/sessions?limit=40
POST /api/v1/scans
GET  /api/v1/scans/{session_id}
POST /api/v1/scans/{session_id}/cancel
GET  /api/v1/evidence?session_id={session_id}
GET  /api/v1/evidence/{session_id}
GET  /api/v1/evidence/{session_id}/download
GET  /api/v1/interest
POST /api/v1/interest/{cluster_id}/explain
GET  /api/v1/catalog/observations
GET  /api/v1/catalog/clusters
GET  /api/v1/catalog/activity?cluster_id={cluster_id}
GET  /api/v1/known-devices
POST /api/v1/known-devices
POST /api/v1/captures
GET  /api/v1/captures/{session_id}
GET  /api/v1/captures/{session_id}/data
POST /api/v1/captures/{session_id}/cancel
```

Start a scan with a small JSON body:

```bash
curl -sS -X POST http://127.0.0.1:8787/api/v1/scans \
  -H 'Content-Type: application/json' \
  -d '{"duration_seconds":10,"frequencies_hz":[433920000,915000000]}'
```

The response is `202` with a `session` object. Its state moves through
`idle -> running -> completed|cancelled|failed`; a created session is returned
as `running` because the service starts it immediately. Poll its GET endpoint,
then retrieve JSONL-normalized evidence from the evidence endpoint.

`rtl_433` records are marked `kind: "decoded"` and preserve the decoder JSON.
`rtl_power` records are marked `kind: "spectrum_sample"`; they are signal
evidence, not a device identification. No unknown record is promoted to a
trusted Home Assistant event automatically. Raw I/Q captures are downloaded
separately and are never promoted automatically; open them in URH, GNU Radio,
or SDR++ for authorized offline investigation.

## Configuration

Configuration is supplied through `AppConfig` or environment variables. The
default bind is loopback; choose a different bind explicitly only when the
network exposure is intended.

```text
OPENRF_SDR_HOST
OPENRF_SDR_PORT
OPENRF_SDR_PUBLIC_URL
OPENRF_SDR_DATA_DIR
OPENRF_SDR_DEFAULT_DURATION_SECONDS
OPENRF_SDR_RTL433_EXECUTABLE
OPENRF_SDR_RTL_POWER_EXECUTABLE
OPENRF_SDR_RTL_TCP_EXECUTABLE
OPENRF_SDR_RTL_SDR_EXECUTABLE
OPENRF_SDR_MOSQUITTO_PUB_EXECUTABLE
OPENRF_SDR_MQTT_ENABLED
OPENRF_SDR_MQTT_HOST
OPENRF_SDR_MQTT_PORT
OPENRF_SDR_MQTT_TOPIC_PREFIX
OPENRF_SDR_MQTT_USERNAME
OPENRF_SDR_MQTT_PASSWORD
OPENRF_SDR_MQTT_DISCOVERY
OPENRF_SDR_MQTT_DISCOVERY_PREFIX
OPENRF_SDR_DISCOVERY_ENABLED
OPENRF_SDR_DISCOVERY_INTERVAL_SECONDS
OPENRF_SDR_DISCOVERY_DURATION_SECONDS
OPENRF_SDR_AI_ENABLED
OPENRF_SDR_AI_ENDPOINT
OPENRF_SDR_AI_MODEL
OPENRF_SDR_AI_API_KEY
OPENRF_SDR_AI_TIMEOUT_SECONDS
```

Credentials are read only from configuration/environment and are not included
in capability documents, health responses, logs, source, or this documentation.
The publisher uses a small standard-library MQTT 3.1.1 socket client with
retained state and an offline last-will. Credentials are sent only inside the
broker connection and never placed in a subprocess argument list. If the
configured broker cannot be reached, MQTT is reported as degraded and the HTTP
service remains available.

AI explanations are disabled by default. When explicitly enabled, the configured
OpenAI-compatible endpoint receives selected Explorer evidence only. Responses
must cite supplied observation IDs, set `authoritative` to `false`, and choose a
bounded receive-only follow-up action. Accepted explanations are cached and never
mutate Sentinel, trusted MQTT state, Home Assistant security state, or any
transmit/replay path.

When MQTT is enabled, the service publishes under the receive-only Explorer
namespace `openrf/explorer/<node>` (default node: `sdr-companion`):

```text
{prefix}/availability
{prefix}/health
{prefix}/capabilities
{prefix}/sessions/{session_id}/status
{prefix}/scans/{session_id}/evidence
{prefix}/last_scan
{prefix}/last_capture
{prefix}/observations
{prefix}/interesting
{prefix}/clusters/{fingerprint_hash}
```

Observation and Interesting Now messages are non-retained evidence events;
cluster summaries are retained catalog state. When discovery is enabled, retained Home Assistant sensor configuration is
published under the configured discovery prefix for health, companion version,
last scan, evidence count, last capture state, and capture size. Availability
uses the standard `online`/`offline` payloads.

## Optional tools and hardware

Install the SDR tools using the package method appropriate for the host. The
companion does not assume a USB device exists. A tool can be present while the
USB dongle is absent; in that case the scan process exits unsuccessfully and
the session explains that the SDR may be unavailable. This is intentional: a
successful HTTP request means that a bounded session was accepted, not that a
physical signal was found.

Use only frequencies and signals you are authorized to receive, and follow
local radio, privacy, and equipment rules. This package is passive by design.

## Tests

The package test suite uses only `unittest` and the Python standard library:

```bash
python3 -m unittest discover -s /root/Vibe/Hassio/OpenRF-ESP32/host/sdr_companion/tests -t /root/Vibe/Hassio/OpenRF-ESP32/host/sdr_companion -v
```
