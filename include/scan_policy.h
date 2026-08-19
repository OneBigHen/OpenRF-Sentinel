#pragma once

#include <cmath>
#include <cstdint>

#include "rf_policy.h"

// A CC1101 scan is a bounded sequence of narrowband receive windows. It is
// deliberately not a background scanner and never represents full-spectrum
// coverage. Keep these limits small enough that door monitoring is restored
// promptly even when the operator walks away from the UI.
constexpr uint8_t OPENRF_MAX_SCAN_FREQUENCIES = 5;
constexpr uint32_t OPENRF_SCAN_MIN_DWELL_MS = 1000;
constexpr uint32_t OPENRF_SCAN_MAX_DWELL_MS = 15000;
constexpr uint32_t OPENRF_SCAN_MAX_TOTAL_MS = 60000;
constexpr float OPENRF_SCAN_HOME_FREQUENCY_MHZ = 345.0F;

struct ScanPlan {
  float frequenciesMHz[OPENRF_MAX_SCAN_FREQUENCIES] = {};
  uint8_t count = 0;
  uint32_t dwellMs = 3000;
  bool permitHomeProfile = false;
};

enum class ScanPlanError : uint8_t {
  None,
  Empty,
  TooManyFrequencies,
  UnsupportedFrequency,
  DuplicateFrequency,
  InvalidDwell,
  TotalDurationExceeded,
  HomeProfileRequiresOptIn,
};

inline bool scanPlanFrequencyNear(float left, float right) {
  return std::isfinite(left) && std::isfinite(right) &&
         std::fabs(left - right) <= 0.01F;
}

inline ScanPlanError validateScanPlan(const ScanPlan& plan) {
  if (plan.count == 0) return ScanPlanError::Empty;
  if (plan.count > OPENRF_MAX_SCAN_FREQUENCIES) {
    return ScanPlanError::TooManyFrequencies;
  }
  if (plan.dwellMs < OPENRF_SCAN_MIN_DWELL_MS ||
      plan.dwellMs > OPENRF_SCAN_MAX_DWELL_MS) {
    return ScanPlanError::InvalidDwell;
  }
  if (static_cast<uint64_t>(plan.count) * plan.dwellMs > OPENRF_SCAN_MAX_TOTAL_MS) {
    return ScanPlanError::TotalDurationExceeded;
  }

  for (uint8_t i = 0; i < plan.count; ++i) {
    if (!rfFrequencySupported(plan.frequenciesMHz[i])) {
      return ScanPlanError::UnsupportedFrequency;
    }
    if (scanPlanFrequencyNear(plan.frequenciesMHz[i], OPENRF_SCAN_HOME_FREQUENCY_MHZ) &&
        !plan.permitHomeProfile) {
      return ScanPlanError::HomeProfileRequiresOptIn;
    }
    for (uint8_t j = 0; j < i; ++j) {
      if (scanPlanFrequencyNear(plan.frequenciesMHz[i], plan.frequenciesMHz[j])) {
        return ScanPlanError::DuplicateFrequency;
      }
    }
  }
  return ScanPlanError::None;
}

inline const char* scanPlanErrorName(ScanPlanError error) {
  switch (error) {
    case ScanPlanError::None: return "ok";
    case ScanPlanError::Empty: return "empty_frequency_list";
    case ScanPlanError::TooManyFrequencies: return "too_many_frequencies";
    case ScanPlanError::UnsupportedFrequency: return "unsupported_frequency";
    case ScanPlanError::DuplicateFrequency: return "duplicate_frequency";
    case ScanPlanError::InvalidDwell: return "invalid_dwell";
    case ScanPlanError::TotalDurationExceeded: return "total_duration_exceeded";
    case ScanPlanError::HomeProfileRequiresOptIn:
      return "home_profile_requires_explicit_opt_in";
  }
  return "invalid_plan";
}

inline ScanPlan defaultScanPlan() {
  ScanPlan plan;
  plan.frequenciesMHz[0] = 315.0F;
  plan.frequenciesMHz[1] = 433.92F;
  plan.frequenciesMHz[2] = 868.35F;
  plan.frequenciesMHz[3] = 915.0F;
  plan.count = 4;
  plan.dwellMs = 3000;
  plan.permitHomeProfile = false;
  return plan;
}
