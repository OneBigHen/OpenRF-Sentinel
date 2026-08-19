#pragma once

#include <stdint.h>

uint8_t cc1101ReadCommand(uint8_t address, bool statusRegister);
bool cc1101IdentityPlausible(uint8_t partnum, uint8_t version);
bool cc1101IdentityStable(const uint8_t* partnums, const uint8_t* versions,
                          uint8_t sampleCount, uint8_t minimumMatches,
                          uint8_t& verifiedPartnum,
                          uint8_t& verifiedVersion);
