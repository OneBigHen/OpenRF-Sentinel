#include <cstdio>

#include "security_state.h"

namespace {
int failures = 0;

void expect(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}
}  // namespace

int main() {
  SecurityState state{};
  expect(!state.known, "a newly constructed enrolled state must be unknown");

  const SecurityStateUpdate firstOpen = securityApplyObservation(state, true, 100);
  expect(firstOpen.previous == SecurityContactState::UNKNOWN &&
             firstOpen.current == SecurityContactState::OPEN && !firstOpen.transitioned &&
             state.known && state.lastSeenMs == 100 && state.transitionCount == 0,
         "the first valid observation confirms state without a fake transition");

  const SecurityStateUpdate repeat = securityApplyObservation(state, true, 200);
  expect(!repeat.transitioned && state.lastSeenMs == 200 && state.transitionCount == 0,
         "a repeated or heartbeat observation refreshes last_seen only");

  const SecurityStateUpdate close = securityApplyObservation(state, false, 250);
  expect(close.previous == SecurityContactState::OPEN &&
             close.current == SecurityContactState::CLOSED && close.transitioned &&
             state.lastTransitionMs == 250 && state.transitionCount == 1,
         "open to close inside a dedup window remains a real transition");

  if (failures) return 1;
  std::puts("PASS Sentinel security state machine");
  return 0;
}
