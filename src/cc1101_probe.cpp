#include "cc1101_probe.h"

uint8_t cc1101ReadCommand(uint8_t address, bool statusRegister) {
  constexpr uint8_t READ_SINGLE = 0x80;
  constexpr uint8_t STATUS_ACCESS = 0x40;
  return static_cast<uint8_t>((address & 0x3F) | READ_SINGLE |
                              (statusRegister ? STATUS_ACCESS : 0));
}

bool cc1101IdentityPlausible(uint8_t partnum, uint8_t version) {
  return partnum == 0x00 && version != 0x00 && version != 0xFF &&
         version != 0xFC;
}

bool cc1101IdentityStable(const uint8_t* partnums, const uint8_t* versions,
                          uint8_t sampleCount, uint8_t minimumMatches,
                          uint8_t& verifiedPartnum,
                          uint8_t& verifiedVersion) {
  if (!partnums || !versions || sampleCount == 0 || minimumMatches == 0 ||
      minimumMatches > sampleCount) {
    return false;
  }

  for (uint8_t candidate = 0; candidate < sampleCount; ++candidate) {
    if (!cc1101IdentityPlausible(partnums[candidate], versions[candidate])) {
      continue;
    }
    uint8_t matches = 0;
    for (uint8_t sample = 0; sample < sampleCount; ++sample) {
      if (partnums[sample] == partnums[candidate] &&
          versions[sample] == versions[candidate]) {
        ++matches;
      }
    }
    if (matches >= minimumMatches) {
      verifiedPartnum = partnums[candidate];
      verifiedVersion = versions[candidate];
      return true;
    }
  }
  return false;
}
