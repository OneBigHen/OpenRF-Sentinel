#include "security_state.h"

SecurityStateUpdate securityApplyObservation(SecurityState& state,
                                              bool contactOpen,
                                              uint32_t nowMs) {
  const SecurityContactState previous =
      state.known ? (state.contactOpen ? SecurityContactState::OPEN
                                       : SecurityContactState::CLOSED)
                  : SecurityContactState::UNKNOWN;
  const bool transitioned = state.known && state.contactOpen != contactOpen;
  state.known = true;
  state.contactOpen = contactOpen;
  state.lastSeenMs = nowMs;
  if (transitioned) {
    state.lastTransitionMs = nowMs;
    state.transitionCount++;
  }
  return SecurityStateUpdate{
      transitioned,
      previous,
      contactOpen ? SecurityContactState::OPEN : SecurityContactState::CLOSED,
  };
}

const char* securityContactStateName(SecurityContactState state) {
  switch (state) {
    case SecurityContactState::OPEN: return "open";
    case SecurityContactState::CLOSED: return "closed";
    default: return "unknown";
  }
}
