#include <cstdio>
#include <cstring>

#include "web_auth.h"

namespace {
int failures = 0;

void expect(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}
}  // namespace

int main() {
  const char* valid =
      "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  char changed[OPENRF_WEB_TOKEN_HEX_LENGTH + 1];
  std::strcpy(changed, valid);
  changed[0] = 'f';

  expect(webAuthTokenIsValid(valid), "64 lowercase hex characters are valid");
  expect(!webAuthTokenIsValid(""), "empty tokens are invalid");
  expect(!webAuthTokenIsValid("0123456789abcdef"), "short tokens are invalid");
  expect(!webAuthTokenIsValid(
              "0123456789ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef"),
         "uppercase tokens are invalid");
  expect(!webAuthTokenIsValid(
              "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdeg"),
         "non-hex tokens are invalid");
  expect(webAuthTokenMatches(valid, valid), "matching tokens authenticate");
  expect(!webAuthTokenMatches(valid, changed), "changed tokens do not authenticate");
  expect(!webAuthTokenMatches(nullptr, valid), "missing stored token fails closed");
  expect(!webAuthTokenMatches(valid, nullptr), "missing presented token fails closed");

  char generated[OPENRF_WEB_TOKEN_HEX_LENGTH + 1];
  expect(webAuthGenerateToken(generated, sizeof(generated)), "token generation succeeds");
  expect(webAuthTokenIsValid(generated), "generated tokens use the required format");
  expect(!webAuthGenerateToken(generated, OPENRF_WEB_TOKEN_HEX_LENGTH),
         "undersized token buffers are rejected");

  expect(webAuthRouteRequiresAuthentication("/"), "root UI requires authentication");
  expect(webAuthRouteRequiresAuthentication("/api/status"), "status API requires authentication");
  expect(webAuthRouteRequiresAuthentication("/api/system/ota"), "OTA requires authentication");
  expect(webAuthRouteRequiresAuthentication("/unknown"), "unknown web paths fail closed");
  expect(!webAuthRouteRequiresAuthentication(nullptr), "null paths are rejected safely");

  if (failures) return 1;
  std::puts("PASS web auth policy");
  return 0;
}
