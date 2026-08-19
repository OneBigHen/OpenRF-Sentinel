# 2GIG Fixture Format

Each committed or private fixture is one JSON object in a `.json` file. A
fixture is evidence, not trusted state.

Required fields:

- `schema_version`: `1`
- `fixture_id`, `sensor_name`, `physical_action`, `captured_at`
- `firmware_sha`: a verified 40-character source/build SHA for strict release
  evidence; `unverified-live` is allowed only while collecting diagnostics
- `frequency_hz`: `345000000`
- `rssi_dbm`, `crc_valid`, `packet_hex`
- `raw_pulses_us`: original signed edge durations exactly as returned by the
  Sentinel
- `normalized_pulses_us`: same-sign runs merged for decoder analysis

When `--firmware-sha` is omitted, the collector uses the verified 40-character
`firmware_sha` reported by `/api/status`; otherwise it records
`unverified-live`. The build metadata script supplies that field from the Git
commit used to build the firmware.

`physical_action` is one of `open`, `close`, `heartbeat`, `tamper`,
`battery_low`, or `noise`. Open and close labels must be recorded at the time
of the controlled physical action. A historical API response or an inferred
status byte is not a substitute for a label.

For a CRC-valid 2GIG packet, `packet_hex` is the six-byte decoded packet,
`channel` is the high nibble of byte 0, `device_id` is the stable 20-bit
identity from bytes 0–2, and `status_byte` is byte 3. Bytes 4–5 remain in
`packet_hex` so CRC evidence is preserved. Invalid/noise captures keep
`crc_valid: false` and may use `packet_hex: null`.

Use `tools/collect_2gig_fixture.py` to collect one packet after arming a
physical action, and use its `--validate` mode before adding evidence. Keep
private raw corpora outside git; commit only redacted/synthetic fixtures when
privacy requires it.
