#include <cstdint>
#include <cstdio>

#include "cc1101_probe.h"

uint8_t __attribute__((weak)) cc1101ReadCommand(uint8_t, bool) { return 0; }
bool __attribute__((weak)) cc1101IdentityPlausible(uint8_t, uint8_t) {
  return false;
}
bool __attribute__((weak)) cc1101IdentityStable(
    const uint8_t*, const uint8_t*, uint8_t, uint8_t, uint8_t&, uint8_t&) {
  return false;
}

int main() {
  if (cc1101ReadCommand(0x30, true) != 0xF0 ||
      cc1101ReadCommand(0x31, true) != 0xF1) {
    std::fprintf(stderr,
                 "FAIL: CC1101 status registers require READ plus status/burst access\n");
    return 1;
  }
  if (cc1101ReadCommand(0x02, false) != 0x82) {
    std::fprintf(stderr, "FAIL: normal config registers require single READ\n");
    return 1;
  }
  if (!cc1101IdentityPlausible(0x00, 0x14) ||
      cc1101IdentityPlausible(0xFF, 0xFC) ||
      cc1101IdentityPlausible(0x00, 0xFF)) {
    std::fprintf(stderr, "FAIL: invalid floating-bus identities must be rejected\n");
    return 1;
  }

  const uint8_t parts[] = {0xFF, 0x00, 0x00, 0x00, 0x00};
  const uint8_t versions[] = {0xFC, 0x14, 0x14, 0x14, 0x14};
  uint8_t part = 0xFF;
  uint8_t version = 0xFF;
  if (!cc1101IdentityStable(parts, versions, 5, 3, part, version) ||
      part != 0x00 || version != 0x14) {
    std::fprintf(stderr,
                 "FAIL: bounded startup samples should recover a stable valid identity\n");
    return 1;
  }

  const uint8_t unstableParts[] = {0x00, 0xFF, 0x00, 0x00, 0xFF};
  const uint8_t unstableVersions[] = {0x04, 0xFC, 0x14, 0x17, 0xFF};
  if (cc1101IdentityStable(unstableParts, unstableVersions, 5, 3,
                           part, version)) {
    std::fprintf(stderr, "FAIL: inconsistent identities must not pass startup\n");
    return 1;
  }

  std::puts("PASS CC1101 probe commands and identity consensus");
  return 0;
}
