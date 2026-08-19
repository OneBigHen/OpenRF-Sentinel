#include <cstdio>
#include <cstdint>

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
  const uint64_t openCode = (static_cast<uint64_t>(0x2) << 44) |
                            (static_cast<uint64_t>(0x12345) << 24) |
                            (static_cast<uint64_t>(0xA2) << 16) | 0xBEEF;
  const uint64_t closedCode = (openCode & ~(static_cast<uint64_t>(0xFF) << 16)) |
                              (static_cast<uint64_t>(0x82) << 16);
  const uint64_t heartbeatCode = (openCode & ~(static_cast<uint64_t>(0xFF) << 16)) |
                                 (static_cast<uint64_t>(0xA6) << 16);

  const TwoGigRawFields open = twoGigExtractRaw(openCode);
  const TwoGigRawFields closed = twoGigExtractRaw(closedCode);
  const TwoGigRawFields heartbeat = twoGigExtractRaw(heartbeatCode);
  expect(open.channel == 0x2 && open.deviceId == 0x12345 && open.status == 0xA2 &&
             open.crc == 0xBEEF,
         "raw 2GIG fields must extract from the six-byte value");
  expect(twoGigStableIdentity(open) == twoGigStableIdentity(closed) &&
             twoGigStableIdentity(open) == twoGigStableIdentity(heartbeat),
         "status and CRC changes must not change stable identity");
  const TwoGigRawFields legacy = twoGigExtractRaw(openCode);
  expect(legacy.deviceId == open.deviceId && legacy.channel == open.channel,
         "legacy full-packet enrollment must recover the current stable identity fields");
  expect(twoGigContactOpen(open.status) && !twoGigContactOpen(closed.status),
         "provisional contact mapping must preserve open and closed status");
  expect(twoGigInterpretStatus(0x58).tamper && twoGigInterpretStatus(0x58).alarm &&
             twoGigInterpretStatus(0x58).batteryLow,
         "semantic status mapping must expose independent flags");

  expect(twoGigIdentityMatches(0x12345, 0x2, 0x12345, 0x2),
         "the same 2GIG transmitter on the enrolled channel must match");
  expect(!twoGigIdentityMatches(0x12345, 0x2, 0x12345, 0x4),
         "the same transmitter on a different channel must not match");
  expect(twoGigIdentityMatches(0x12345, TWO_GIG_UNKNOWN_CHANNEL, 0x12345, 0x4),
         "legacy enrollment without a persisted channel must remain migratable");
  expect(!twoGigIdentityMatches(0x12345, 0x2, 0x54321, 0x2),
         "a different 2GIG transmitter must not match");

  if (failures) return 1;
  std::puts("PASS 2GIG raw contract and provisional semantics");
  return 0;
}
