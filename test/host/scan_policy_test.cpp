#include <cassert>
#include <iostream>

#include "scan_policy.h"

int main() {
  ScanPlan plan = defaultScanPlan();
  assert(validateScanPlan(plan) == ScanPlanError::None);

  ScanPlan home = plan;
  home.frequenciesMHz[home.count++] = 345.0F;
  assert(validateScanPlan(home) == ScanPlanError::HomeProfileRequiresOptIn);
  home.permitHomeProfile = true;
  assert(validateScanPlan(home) == ScanPlanError::TotalDurationExceeded ||
         validateScanPlan(home) == ScanPlanError::None);

  ScanPlan duplicate = plan;
  duplicate.frequenciesMHz[1] = 315.005F;
  assert(validateScanPlan(duplicate) == ScanPlanError::DuplicateFrequency);

  ScanPlan unsupported = plan;
  unsupported.frequenciesMHz[0] = 500.0F;
  assert(validateScanPlan(unsupported) == ScanPlanError::UnsupportedFrequency);

  ScanPlan dwell = plan;
  dwell.dwellMs = 999;
  assert(validateScanPlan(dwell) == ScanPlanError::InvalidDwell);
  dwell.dwellMs = 15001;
  assert(validateScanPlan(dwell) == ScanPlanError::InvalidDwell);

  ScanPlan tooLong = plan;
  tooLong.frequenciesMHz[tooLong.count++] = 387.0F;
  tooLong.dwellMs = 15000;
  assert(validateScanPlan(tooLong) == ScanPlanError::TotalDurationExceeded);

  ScanPlan empty = plan;
  empty.count = 0;
  assert(validateScanPlan(empty) == ScanPlanError::Empty);

  std::cout << "PASS bounded CC1101 scan policy\n";
}
