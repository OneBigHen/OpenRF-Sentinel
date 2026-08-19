#pragma once

#include <stdint.h>

// Proven responsive ISR baseline. Live 2GIG captures contain merged data runs
// through 557 us; a larger 5 ms trial grouped ambient chatter and starved HTTP.
constexpr uint32_t OPENRF_CAPTURE_QUIET_GAP_US = 700;

constexpr bool openRfGapEndsBurst(uint32_t quietUs) {
  return quietUs > OPENRF_CAPTURE_QUIET_GAP_US;
}

constexpr uint16_t openRfTerminalRunUs(uint32_t quietUs) {
  return openRfGapEndsBurst(quietUs) ? 140 : 0;
}
