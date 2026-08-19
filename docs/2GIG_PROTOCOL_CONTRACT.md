# 2GIG protocol contract

This document separates what the decoder validates from what firmware
currently interprets. The interpretation is provisional until the labeled
physical corpus for every installed door is captured.

## Raw frame

The Manchester decoder returns a 48-bit value containing six bytes:

```text
C IIIII EE SS SS
| |     |  \-- two-byte CRC
| |     \----- status
| \----------- 20-bit transmitter id
\------------- 4-bit channel
```

The protocol decoder accepts only a complete Manchester frame with a valid
CRC. Truncation, preamble errors, corruption and deterministic noise remain
invalid observations and must not reach the enrolled-state path.

## Stable identity

Enrollment identity is `(channel, transmitter_id)`. The status byte and CRC
are excluded because they change between contact transitions, heartbeat and
other valid observations. The current API keeps the historical five-digit
`device_id` field and also computes `stableIdentity` internally as the packed
channel/transmitter value. New V3 RX-slot records persist the channel in the
previously reserved header byte; legacy records bind and persist their channel
on the first CRC-valid matching observation, so a same transmitter on another
channel cannot silently become the enrolled device.

During V2 migration, the firmware derives the five-digit transmitter ID and
channel from the stored six-byte packet, then switches the record to stable
identity matching. This preserves old enrollments across status and CRC changes
instead of treating the full legacy packet as the device ID.

## Status semantics

The current software mapping is:

| Bit | Current interpretation |
| --- | --- |
| `0x40` | tamper |
| `0x20` | contact/reed open indication |
| `0x10` | alarm |
| `0x08` | battery low |
| `0x04` | heartbeat |

`0x20` is intentionally shared by `contact` and `reed` for compatibility
with the historical `0xA2` open / `0x82` closed evidence. This is not marked
as hardware-proven by the provisional Side Door development scope. A final
release requires labeled open and closed captures for Back, Side and Front
Door and must revise this table if those fixtures disprove the mapping.

## Trust boundary

Only CRC-valid protocol observations can update Sentinel state. Explorer
decodes, frequency matches, fuzzy clusters and AI explanations never write
trusted door state, enrollment, MQTT Sentinel topics or transmit jobs.
