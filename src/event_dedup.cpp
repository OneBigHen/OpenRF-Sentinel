#include "event_dedup.h"

bool twoGigShouldSuppress(const TwoGigDedupState& previous,
                          const TwoGigEventKey& current,
                          uint32_t nowMs, uint32_t windowMs) {
  if (!previous.valid) return false;
  if (previous.key.deviceId != current.deviceId ||
      previous.key.channel != current.channel ||
      previous.key.status != current.status) {
    return false;
  }
  return static_cast<uint32_t>(nowMs - previous.publishedAtMs) < windowMs;
}

void twoGigRememberPublished(TwoGigDedupState& state,
                             const TwoGigEventKey& event,
                             uint32_t nowMs) {
  state.valid = true;
  state.key = event;
  state.publishedAtMs = nowMs;
}
