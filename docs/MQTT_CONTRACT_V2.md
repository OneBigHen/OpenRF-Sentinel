# MQTT and Home Assistant contract v2

## Namespaces

The Sentinel owns the authoritative security namespace. The node name is the
sanitized Sentinel hostname:

```text
openrf/sentinel/<node>/availability
openrf/sentinel/<node>/health
openrf/sentinel/<node>/security/<device_id>/state
openrf/sentinel/<node>/security/<device_id>/event
openrf/sentinel/<node>/security/<device_id>/diagnostics
openrf/sentinel/<node>/radio/status
```

The host Explorer remains independent under its configured node prefix. Its
default is `openrf/explorer/sdr-companion`:

```text
openrf/explorer/<node>/availability
openrf/explorer/<node>/health
openrf/explorer/<node>/observations
openrf/explorer/<node>/interesting
openrf/explorer/<node>/clusters/<fingerprint_hash>
openrf/explorer/<node>/sessions/<session_id>/status
```

Explorer topics are evidence and health only. Configuration rejects
`openrf/sentinel/*` and other non-Explorer `openrf/*` prefixes; Explorer never
writes Sentinel security topics.

## Door state

`/security/<device_id>/state` is retained and includes `contact_state` with one of
`unknown`, `open` or `closed`. `state_confirmed` is false after boot/reconnect
and becomes true only after a fresh integrity-valid 2GIG observation. The
legacy `contact_open` boolean remains for migration but is not the Home
Assistant contact entity source.

The global Sentinel availability topic is retained with `online`/`offline`.
Home Assistant contact discovery uses the retained state topic plus this
availability topic, so a retained old state cannot mask a Sentinel outage.

## Observation fields

The retained state and non-retained event payload expose separate fields for
`contact_state`, `previous_contact_state`, `state_transition`, `tamper`,
`alarm`, `battery_low`, `heartbeat`, `rssi_dbm`, `last_seen_ms`, raw
`event_code`, explicit raw `status_byte`, and `state_confirmed`. Event payloads use `event: pressed` for
the existing automation trigger and carry `observation_type` to distinguish
transitions, heartbeats and ordinary observations.

## Migration

Existing RX-slot Home Assistant unique IDs remain slot-based, so rename and
firmware update do not create duplicate entities. Discovery republishes those
same unique IDs with the new Sentinel security state topic. Existing retained
`openrf/<hostname>/rxslot/<slot>/*` data is historical and must not be treated
as current after migration; the new availability topic controls entity
availability. Existing automations should read the contact entity or
`contact_state`; do not treat the generic `pressed` event as door state.
