#include <cstdio>
#include <cstdint>
#include <vector>

#include "protocol_decoder.h"

namespace {
struct SyntheticFrame {
  std::vector<int16_t> pulses;
  uint64_t code = 0;
};

uint16_t crc16(const uint8_t* data, uint8_t length, uint16_t polynomial) {
  uint16_t crc = 0;
  for (uint8_t i = 0; i < length; ++i) {
    crc ^= static_cast<uint16_t>(data[i]) << 8;
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ polynomial)
                           : static_cast<uint16_t>(crc << 1);
    }
  }
  return crc;
}

SyntheticFrame makeSynthetic2GigFrame(uint8_t first, uint8_t second,
                                       uint8_t third, uint8_t fourth) {
  uint8_t bytes[6] = {first, second, third, fourth, 0, 0};
  const uint16_t polynomial = (first >> 4) == 0x8 ? 0x8005 : 0x8050;
  const uint16_t crc = crc16(bytes, 4, polynomial);
  bytes[4] = static_cast<uint8_t>(crc >> 8);
  bytes[5] = static_cast<uint8_t>(crc);

  SyntheticFrame frame;
  frame.pulses.reserve(24 + 48 * 2);
  const uint8_t preamble[24] = {
      0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
      0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 0,
  };
  for (uint8_t level : preamble) frame.pulses.push_back(level ? 140 : -140);

  for (uint8_t byte : bytes) {
    for (int8_t bit = 7; bit >= 0; --bit) {
      const bool value = (byte & (1U << bit)) != 0;
      frame.pulses.push_back(value ? -140 : 140);
      frame.pulses.push_back(value ? 140 : -140);
    }
    frame.code = (frame.code << 8) | byte;
  }
  return frame;
}

bool expect(bool condition, const char* message) {
  if (condition) return true;
  std::fprintf(stderr, "FAIL: %s\n", message);
  return false;
}
}  // namespace

int main() {
  const SyntheticFrame frame = makeSynthetic2GigFrame(0x21, 0x12, 0x34, 0x56);
  const ProtocolDecodeResult decoded =
      protocolDecode(frame.pulses.data(), frame.pulses.size());
  if (!expect(decoded.valid && decoded.protocol == OpenRfProtocol::GIG_2G &&
                  decoded.code == frame.code && decoded.repeats == 1,
              "synthetic 2GIG frame should decode with its CRC-valid code") ||
      !expect(protocolProvidesStrongIntegrity(decoded),
              "CRC-valid 2GIG frame should provide strong integrity")) {
    return 1;
  }

  std::vector<int16_t> splitRun = frame.pulses;
  splitRun[1] = 80;
  splitRun.insert(splitRun.begin() + 2, 60);
  const ProtocolDecodeResult splitDecoded =
      protocolDecode(splitRun.data(), splitRun.size());
  if (!expect(splitDecoded.valid && splitDecoded.code == frame.code,
              "same-level pulse fragments should normalize before decoding")) {
    return 1;
  }

  std::vector<int16_t> repeated(frame.pulses);
  repeated.push_back(-6000);
  repeated.insert(repeated.end(), frame.pulses.begin(), frame.pulses.end());
  const ProtocolDecodeResult repeatedDecoded =
      protocolDecode(repeated.data(), repeated.size());
  if (!expect(repeatedDecoded.valid && repeatedDecoded.code == frame.code &&
                  repeatedDecoded.repeats >= 2,
              "two synthetic packets separated by a quiet gap should repeat")) {
    return 1;
  }

  std::vector<int16_t> truncated(frame.pulses.begin(), frame.pulses.begin() + 50);
  if (!expect(!protocolDecode(truncated.data(), truncated.size()).valid,
              "truncated packet must not decode")) {
    return 1;
  }

  uint32_t noiseState = 0x13579BDFU;
  for (uint8_t sample = 0; sample < 32; ++sample) {
    int16_t noise[140];
    for (uint16_t i = 0; i < 140; ++i) {
      noiseState = noiseState * 1664525U + 1013904223U;
      const int16_t width = static_cast<int16_t>(80 + (noiseState % 3921));
      noise[i] = (i & 1U) ? -width : width;
    }
    if (!expect(!protocolDecode(noise, 140).valid,
                "deterministic random noise must not decode")) {
      return 1;
    }
  }

  std::puts("PASS synthetic 2GIG decoder regression");
  return 0;
}
