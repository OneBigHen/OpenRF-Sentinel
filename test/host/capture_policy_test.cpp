#include <cstdio>

#include "capture_policy.h"

int main() {
  if (openRfGapEndsBurst(557)) {
    std::fprintf(stderr, "FAIL: a merged Manchester run must not end the burst\n");
    return 1;
  }
  if (openRfGapEndsBurst(650)) {
    std::fprintf(stderr, "FAIL: a longer merged data run must remain captured\n");
    return 1;
  }
  if (!openRfGapEndsBurst(701)) {
    std::fprintf(stderr, "FAIL: a quiet interval beyond the bounded threshold must end the burst\n");
    return 1;
  }
  if (openRfTerminalRunUs(700) != 0 || openRfTerminalRunUs(701) != 140) {
    std::fprintf(stderr, "FAIL: burst completion must restore exactly one terminal half-bit\n");
    return 1;
  }
  std::puts("PASS 2GIG capture quiet-gap policy");
  return 0;
}
