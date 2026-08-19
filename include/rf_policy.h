#pragma once

#include <cmath>
#include <cstdint>

// CC1101 frequency coverage is discontinuous. Keep this policy independent of
// Arduino so it can be tested on the host before a frequency reaches the radio.
enum class RfFrequencyBand : uint8_t {
  Unsupported,
  Low300To348,
  Mid387To464,
  High779To928,
};

enum class RfFrequencyKind : uint8_t {
  Unsupported,
  Home345,
  Fan433,
  Generic,
};

inline RfFrequencyBand rfFrequencyBand(float frequencyMHz) {
  if (!std::isfinite(frequencyMHz)) return RfFrequencyBand::Unsupported;
  if (frequencyMHz >= 300.0F && frequencyMHz <= 348.0F) {
    return RfFrequencyBand::Low300To348;
  }
  if (frequencyMHz >= 387.0F && frequencyMHz <= 464.0F) {
    return RfFrequencyBand::Mid387To464;
  }
  if (frequencyMHz >= 779.0F && frequencyMHz <= 928.0F) {
    return RfFrequencyBand::High779To928;
  }
  return RfFrequencyBand::Unsupported;
}

inline bool rfFrequencySupported(float frequencyMHz) {
  return rfFrequencyBand(frequencyMHz) != RfFrequencyBand::Unsupported;
}

inline bool rfFrequencyNear(float actualMHz, float expectedMHz,
                            float toleranceMHz = 0.5F) {
  return std::isfinite(actualMHz) && std::isfinite(expectedMHz) &&
         std::fabs(actualMHz - expectedMHz) <= toleranceMHz;
}

inline RfFrequencyKind rfFrequencyKind(float frequencyMHz) {
  if (!rfFrequencySupported(frequencyMHz)) return RfFrequencyKind::Unsupported;
  // Classification selects a tuning profile, so only identify the named
  // profiles at their actual center frequencies. Nearby saved frequencies
  // must remain generic or their stored value could be silently replaced.
  if (rfFrequencyNear(frequencyMHz, 345.0F, 0.01F)) return RfFrequencyKind::Home345;
  if (rfFrequencyNear(frequencyMHz, 433.92F, 0.01F)) return RfFrequencyKind::Fan433;
  return RfFrequencyKind::Generic;
}

inline const char* rfFrequencyBandName(RfFrequencyBand band) {
  switch (band) {
    case RfFrequencyBand::Low300To348: return "300-348 MHz";
    case RfFrequencyBand::Mid387To464: return "387-464 MHz";
    case RfFrequencyBand::High779To928: return "779-928 MHz";
    default: return "unsupported";
  }
}
