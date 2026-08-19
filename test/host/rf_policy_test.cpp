#include <cassert>
#include <cmath>
#include <iostream>

#include "rf_policy.h"

int main() {
  assert(rfFrequencySupported(300.0F));
  assert(rfFrequencySupported(345.0F));
  assert(rfFrequencySupported(348.0F));
  assert(rfFrequencySupported(387.0F));
  assert(rfFrequencySupported(433.92F));
  assert(rfFrequencySupported(464.0F));
  assert(rfFrequencySupported(779.0F));
  assert(rfFrequencySupported(868.35F));
  assert(rfFrequencySupported(915.0F));
  assert(rfFrequencySupported(928.0F));

  assert(!rfFrequencySupported(299.99F));
  assert(!rfFrequencySupported(349.0F));
  assert(!rfFrequencySupported(386.99F));
  assert(!rfFrequencySupported(500.0F));
  assert(!rfFrequencySupported(778.99F));
  assert(!rfFrequencySupported(929.0F));
  assert(!rfFrequencySupported(NAN));

  assert(rfFrequencyKind(345.0F) == RfFrequencyKind::Home345);
  assert(rfFrequencyKind(433.92F) == RfFrequencyKind::Fan433);
  assert(rfFrequencyKind(433.7F) == RfFrequencyKind::Generic);
  assert(rfFrequencyKind(345.4F) == RfFrequencyKind::Generic);
  assert(rfFrequencyKind(868.35F) == RfFrequencyKind::Generic);
  assert(rfFrequencyKind(500.0F) == RfFrequencyKind::Unsupported);
  assert(rfFrequencyNear(433.7F, 433.92F));
  assert(!rfFrequencyNear(434.6F, 433.92F));

  std::cout << "PASS CC1101 frequency policy\n";
}
