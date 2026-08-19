#include <cstring>
#include <iostream>

#include "runtime_guard.h"

namespace {

bool expect(const char* actual, const char* expected, const char* label) {
  if (std::strcmp(actual, expected) == 0) return true;
  std::cerr << "FAIL " << label << ": expected " << expected
            << ", got " << actual << '\n';
  return false;
}

}  // namespace

int main() {
  bool ok = true;
  runtimeGuardFeed();
  ok &= expect(runtimeGuardResetReasonName(1), "power_on", "power-on reset");
  ok &= expect(runtimeGuardResetReasonName(6), "task_watchdog", "task watchdog reset");
  ok &= expect(runtimeGuardResetReasonName(8), "brownout", "brownout reset");
  ok &= expect(runtimeGuardResetReasonName(999), "unknown", "unknown reset");
  if (!ok) return 1;
  std::cout << "PASS runtime guard reset-reason mapping\n";
  return 0;
}
