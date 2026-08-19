#pragma once

#include <stdint.h>

constexpr uint8_t TWO_GIG_UNKNOWN_CHANNEL = 0xFF;

// A decoded 2GIG value is six bytes: four data bytes followed by a two-byte
// CRC.  Keep extraction separate from interpretation so a status-bit change
// cannot silently change enrollment identity.
struct TwoGigRawFields {
  constexpr TwoGigRawFields(uint8_t channelValue = 0, uint32_t deviceValue = 0,
                            uint8_t statusValue = 0, uint16_t crcValue = 0)
      : channel(channelValue), deviceId(deviceValue), status(statusValue), crc(crcValue) {}
  uint8_t channel;
  uint32_t deviceId;
  uint8_t status;
  uint16_t crc;
};

struct TwoGigSemanticFields {
  constexpr TwoGigSemanticFields(bool contactValue = false, bool reedValue = false,
                                 bool alarmValue = false, bool tamperValue = false,
                                 bool batteryValue = false, bool heartbeatValue = false)
      : contactOpen(contactValue), reedOpen(reedValue), alarm(alarmValue),
        tamper(tamperValue), batteryLow(batteryValue), heartbeat(heartbeatValue) {}
  bool contactOpen;
  bool reedOpen;
  bool alarm;
  bool tamper;
  bool batteryLow;
  bool heartbeat;
};

constexpr TwoGigRawFields twoGigExtractRaw(uint64_t code) {
  return TwoGigRawFields(
      static_cast<uint8_t>((code >> 44) & 0x0F),
      static_cast<uint32_t>((code >> 24) & 0xFFFFF),
      static_cast<uint8_t>((code >> 16) & 0xFF),
      static_cast<uint16_t>(code & 0xFFFF));
}

// Stable identity is channel + transmitter id. Status, event, heartbeat and
// CRC are deliberately excluded. The mapping below remains provisional until
// the requested labeled physical corpus proves the status semantics.
constexpr uint32_t twoGigStableIdentity(const TwoGigRawFields& raw) {
  return (static_cast<uint32_t>(raw.channel) << 20) | raw.deviceId;
}

constexpr bool twoGigIdentityMatches(uint32_t expectedDeviceId,
                                      uint8_t expectedChannel,
                                      uint32_t observedDeviceId,
                                      uint8_t observedChannel) {
  return expectedDeviceId == observedDeviceId &&
         (expectedChannel == TWO_GIG_UNKNOWN_CHANNEL ||
          expectedChannel == observedChannel);
}

// Current firmware mapping: bit 0x20 is the contact/reed indication seen in
// the historical DW10-style frames (0xA2 open, 0x82 closed). This is a
// software contract under test, not a substitute for the pending corpus.
constexpr TwoGigSemanticFields twoGigInterpretStatus(uint8_t status) {
  return TwoGigSemanticFields(
      (status & 0x20) != 0,
      (status & 0x20) != 0,
      (status & 0x10) != 0,
      (status & 0x40) != 0,
      (status & 0x08) != 0,
      (status & 0x04) != 0);
}

constexpr bool twoGigContactOpen(uint8_t status) {
  return twoGigInterpretStatus(status).contactOpen;
}
