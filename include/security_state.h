#pragma once

#include <stdint.h>

enum class SecurityContactState : uint8_t {
  UNKNOWN = 0,
  CLOSED = 1,
  OPEN = 2,
};

struct SecurityState {
  bool known = false;
  bool contactOpen = false;
  bool reedOpen = false;
  bool alarm = false;
  bool tamper = false;
  bool batteryLow = false;
  bool heartbeat = false;
  bool statusByteKnown = false;
  uint8_t statusByte = 0;
  uint8_t channel = 0;
  float lastRssiDbm = -127.0F;
  uint8_t lastQuality = 0;
  uint32_t lastSeenMs = 0;
  uint32_t lastTransitionMs = 0;
  uint32_t transitionCount = 0;
};

struct SecurityStateUpdate {
  constexpr SecurityStateUpdate(
      bool transitionedValue = false,
      SecurityContactState previousValue = SecurityContactState::UNKNOWN,
      SecurityContactState currentValue = SecurityContactState::UNKNOWN)
      : transitioned(transitionedValue), previous(previousValue), current(currentValue) {}
  bool transitioned = false;
  SecurityContactState previous = SecurityContactState::UNKNOWN;
  SecurityContactState current = SecurityContactState::UNKNOWN;
};

SecurityStateUpdate securityApplyObservation(SecurityState& state,
                                              bool contactOpen,
                                              uint32_t nowMs);
const char* securityContactStateName(SecurityContactState state);
