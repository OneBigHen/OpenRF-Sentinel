#pragma once
#include <Arduino.h>
#include "protocol_decoder.h"

struct DecodedRFEvent {
  bool valid = false;
  OpenRfProtocol protocolId = OpenRfProtocol::UNKNOWN;
  String protocol;
  String deviceId;
  String command;
  String code;
  uint8_t symbolCount = 0;
  uint16_t pulseLengthUs = 0;
  uint8_t repeats = 0;
  uint8_t quality = 0;
  uint64_t numericCode = 0;
  uint32_t stableIdentity = 0;
  uint8_t channel = 0;
  uint8_t event = 0;
  uint8_t statusByte = 0;
  bool contactOpen = false;
  bool reedOpen = false;
  bool alarm = false;
  bool tamper = false;
  bool batteryLow = false;
  bool heartbeat = false;
};

DecodedRFEvent universalDecode(const int16_t* pulses, uint16_t count);
bool decodedEventMatches(const DecodedRFEvent& event, const String& protocol,
                         const String& deviceId, const String& command,
                         const String& code, bool matchCode,
                         uint8_t expectedChannel = 0xFF);
