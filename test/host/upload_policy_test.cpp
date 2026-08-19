#include <cstdio>

#include "upload_policy.h"

namespace {
int failures = 0;

void expect(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}
}  // namespace

int main() {
  expect(webUploadFits(0, 0, 0), "empty upload fits a zero-byte limit");
  expect(webUploadFits(0, 1024, 1024), "a chunk at the limit is accepted");
  expect(webUploadFits(1024, 0, 1024), "an already-complete upload remains valid");
  expect(!webUploadFits(0, 1025, 1024), "a chunk over the limit is rejected");
  expect(!webUploadFits(1024, 1, 1024), "a cumulative upload over the limit is rejected");
  expect(!webUploadFits(static_cast<size_t>(-1), 0, 1024),
         "an oversized accumulated value fails closed");

  if (failures) return 1;
  std::puts("PASS web upload policy");
  return 0;
}
