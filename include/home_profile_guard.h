#pragma once

#include <stdint.h>

constexpr uint32_t OPENRF_MAX_TEMPORARY_MODE_MS = 65000;

constexpr bool homeProfileAvailable(bool verified, bool locked, bool restorePending) {
  return verified && !locked && !restorePending;
}

constexpr bool homeProfileLeaseExpired(uint32_t startedMs, uint32_t nowMs,
                                       uint32_t leaseMs = OPENRF_MAX_TEMPORARY_MODE_MS) {
  return static_cast<uint32_t>(nowMs - startedMs) > leaseMs;
}
