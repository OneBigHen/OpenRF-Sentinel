#include "web_auth.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(ESP32)
#include <esp_system.h>
#elif defined(ESP8266)
extern "C" {
#include <osapi.h>
}
#else
#include <random>
#endif

namespace {
constexpr char HEX_DIGITS[] = "0123456789abcdef";

bool isLowerHex(char value) {
  return (value >= '0' && value <= '9') ||
         (value >= 'a' && value <= 'f');
}

uint32_t secureRandomWord() {
#if defined(ESP32)
  return esp_random();
#elif defined(ESP8266)
  return static_cast<uint32_t>(os_random());
#else
  static std::random_device device;
  return device();
#endif
}
}  // namespace

bool webAuthTokenIsValid(const char* token) {
  if (token == nullptr || strlen(token) != OPENRF_WEB_TOKEN_HEX_LENGTH) {
    return false;
  }
  for (size_t index = 0; index < OPENRF_WEB_TOKEN_HEX_LENGTH; ++index) {
    if (!isLowerHex(token[index])) return false;
  }
  return token[OPENRF_WEB_TOKEN_HEX_LENGTH] == '\0';
}

bool webAuthTokenMatches(const char* expected, const char* presented) {
  if (!webAuthTokenIsValid(expected) || !webAuthTokenIsValid(presented)) {
    return false;
  }

  unsigned char difference = 0;
  for (size_t index = 0; index < OPENRF_WEB_TOKEN_HEX_LENGTH; ++index) {
    difference |= static_cast<unsigned char>(expected[index] ^ presented[index]);
  }
  return difference == 0;
}

bool webAuthRouteRequiresAuthentication(const char* path) {
  return path != nullptr && path[0] == '/';
}

bool webAuthGenerateToken(char* output, size_t outputCapacity) {
  if (output == nullptr || outputCapacity < OPENRF_WEB_TOKEN_HEX_LENGTH + 1) {
    return false;
  }

  for (size_t wordIndex = 0; wordIndex < OPENRF_WEB_TOKEN_BYTES / sizeof(uint32_t);
       ++wordIndex) {
    const uint32_t word = secureRandomWord();
    for (size_t byteIndex = 0; byteIndex < sizeof(uint32_t); ++byteIndex) {
      const uint8_t byte = static_cast<uint8_t>(word >> (byteIndex * 8));
      const size_t outputIndex = wordIndex * sizeof(uint32_t) * 2 + byteIndex * 2;
      output[outputIndex] = HEX_DIGITS[(byte >> 4) & 0x0F];
      output[outputIndex + 1] = HEX_DIGITS[byte & 0x0F];
    }
  }
  output[OPENRF_WEB_TOKEN_HEX_LENGTH] = '\0';
  return true;
}
