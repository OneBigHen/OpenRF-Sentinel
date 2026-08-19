#include <cstdio>

#include "home_profile_guard.h"

int main() {
  if (!homeProfileAvailable(true, false, false) ||
      homeProfileAvailable(true, true, false) ||
      homeProfileAvailable(true, false, true) ||
      !homeProfileLeaseExpired(100, 65101) ||
      homeProfileLeaseExpired(100, 65100)) {
    std::fprintf(stderr, "FAIL home profile guard policy\n");
    return 1;
  }
  std::puts("PASS home profile guard policy");
  return 0;
}
