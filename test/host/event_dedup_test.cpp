#include <cstdio>

#include "event_dedup.h"
#include "two_gig_event.h"

namespace {
int failures = 0;

void expect(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}
}  // namespace

int main() {
  const TwoGigEventKey open{0x12345, 0xA, 0x80};
  const TwoGigEventKey closed{0x12345, 0xA, 0x00};
  const TwoGigEventKey otherSensor{0x54321, 0xA, 0x80};
  const TwoGigEventKey otherChannel{0x12345, 0x8, 0x80};

  TwoGigDedupState state{};
  expect(twoGigContactOpen(0xA2),
         "status A2 from the physical open action must report open");
  expect(!twoGigContactOpen(0x82),
         "status 82 from the physical close action must report closed");

  expect(!twoGigShouldSuppress(state, open, 1000, OPENRF_2GIG_DEDUP_WINDOW_MS),
         "the first open transmission must publish");
  twoGigRememberPublished(state, open, 1000);
  expect(twoGigShouldSuppress(state, open, 4999, OPENRF_2GIG_DEDUP_WINDOW_MS),
         "an identical open retransmission inside the window must be suppressed");
  expect(!twoGigShouldSuppress(state, closed, 1200, OPENRF_2GIG_DEDUP_WINDOW_MS),
         "open followed quickly by close must never be suppressed");
  expect(!twoGigShouldSuppress(state, otherSensor, 1200, OPENRF_2GIG_DEDUP_WINDOW_MS),
         "another transmitter must not share the deduplication key");
  expect(!twoGigShouldSuppress(state, otherChannel, 1200, OPENRF_2GIG_DEDUP_WINDOW_MS),
         "another channel must not share the deduplication key");
  expect(!twoGigShouldSuppress(state, open, 6000, OPENRF_2GIG_DEDUP_WINDOW_MS),
         "an identical state at the exact window boundary must publish");

  // millis() wraparound remains a bounded unsigned time comparison.
  twoGigRememberPublished(state, open, 0xFFFFFFF0U);
  expect(twoGigShouldSuppress(state, open, 0x20U, OPENRF_2GIG_DEDUP_WINDOW_MS),
         "deduplication must remain correct across millis wraparound");

  if (failures) return 1;
  std::puts("PASS 2GIG state-aware deduplication policy");
  return 0;
}
