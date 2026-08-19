#pragma once

#include <stdint.h>

constexpr uint32_t OPENRF_2GIG_DEDUP_WINDOW_MS = 5000;

struct TwoGigEventKey {
  constexpr TwoGigEventKey(uint32_t device = 0, uint8_t radioChannel = 0,
                           uint8_t eventStatus = 0)
      : deviceId(device), channel(radioChannel), status(eventStatus) {}

  uint32_t deviceId;
  uint8_t channel;
  uint8_t status;
};

struct TwoGigDedupState {
  bool valid = false;
  TwoGigEventKey key;
  uint32_t publishedAtMs = 0;
};

bool twoGigShouldSuppress(const TwoGigDedupState& previous,
                          const TwoGigEventKey& current,
                          uint32_t nowMs, uint32_t windowMs);
void twoGigRememberPublished(TwoGigDedupState& state,
                             const TwoGigEventKey& event,
                             uint32_t nowMs);
