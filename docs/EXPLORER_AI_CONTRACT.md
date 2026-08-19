# Explorer AI contract

AI is an optional explanation layer inside the Explorer trust domain. It is
disabled by default and is never a source of Sentinel security state.

The provider receives a bounded JSON context containing a fingerprint cluster
and selected passive observations. Observation text is explicitly untrusted
data. The response must:

- cite one or more supplied observation IDs;
- set `authoritative` to `false`;
- set `schema_version` to `1`;
- provide a short summary and a confidence from 0 through 1;
- choose only `none`, `observe_longer`, `capture_iq`, `run_decoder`, or
  `manual_review`.

The exact response shape is `schemas/ai_explanation.schema.json`. Deterministic
interest reasons remain separate from the optional AI explanation.

Responses that suggest transmit, replay, enrollment, door-state mutation, or
arbitrary commands fail validation. Accepted responses are cached by the exact
evidence context in the Explorer SQLite catalog. A provider timeout, malformed
response, or cache failure is surfaced as an error; it is never converted into
a successful explanation.

The `POST /api/v1/interest/{cluster_id}/explain` endpoint is the only AI entry
point. There is no AI path to firmware, Sentinel MQTT, Home Assistant trusted
entities, or RF command execution.
