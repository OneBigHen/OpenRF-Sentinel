#include <Arduino.h>
#include "universal_decoder.h"
#include "two_gig_event.h"

namespace {
String hex64(uint64_t value, uint8_t minDigits = 1) {
  char buffer[19];
  const uint32_t high = static_cast<uint32_t>(value >> 32);
  const uint32_t low = static_cast<uint32_t>(value);
  if (high) snprintf(buffer, sizeof(buffer), "%08X%08X", high, low);
  else snprintf(buffer, sizeof(buffer), "%08X", low);
  String result(buffer);
  while (result.length() > minDigits && result[0] == '0') result.remove(0, 1);
  while (result.length() < minDigits) result = "0" + result;
  return result;
}
}

DecodedRFEvent universalDecode(const int16_t* pulses, uint16_t count) {
  const ProtocolDecodeResult decoded = protocolDecode(pulses, count);
  DecodedRFEvent event;
  if (!decoded.valid) return event;

  event.valid = true;
  event.protocolId = decoded.protocol;
  event.protocol = protocolName(decoded.protocol);
  event.symbolCount = decoded.symbolCount;
  event.pulseLengthUs = decoded.pulseLengthUs;
  event.repeats = decoded.repeats;
  event.quality = decoded.quality;
  event.numericCode = decoded.code;
  event.code = hex64(decoded.code);
  event.deviceId = event.code;

  if (decoded.protocol == OpenRfProtocol::GIG_2G) {
    // Raw layout after the Manchester preamble: C IIIII EE SS SS.
    const TwoGigRawFields raw = twoGigExtractRaw(decoded.code);
    const TwoGigSemanticFields semantic = twoGigInterpretStatus(raw.status);

    event.deviceId = hex64(raw.deviceId, 5);
    event.stableIdentity = twoGigStableIdentity(raw);
    event.channel = raw.channel;
    event.statusByte = raw.status;
    event.event = raw.status;
    event.contactOpen = semantic.contactOpen;
    event.reedOpen = semantic.reedOpen;
    event.alarm = semantic.alarm;
    event.tamper = semantic.tamper;
    event.batteryLow = semantic.batteryLow;
    event.heartbeat = semantic.heartbeat;

    String cmd = "channel=" + String(raw.channel, HEX) + " status=" + String(raw.status, HEX);
    if (semantic.tamper) cmd += " tamper";
    if (semantic.reedOpen) cmd += " reed_open";
    if (semantic.alarm) cmd += " alarm";
    if (semantic.batteryLow) cmd += " battery_low";
    if (semantic.heartbeat) cmd += " heartbeat";
    cmd += semantic.contactOpen ? " contact_open" : " contact_closed";
    event.command = cmd;
  }

  return event;
}

bool decodedEventMatches(const DecodedRFEvent& event, const String& protocol,
                         const String& deviceId, const String& command,
                         const String& code, bool matchCode,
                         uint8_t expectedChannel) {
  if (!event.valid || !event.protocol.equalsIgnoreCase(protocol)) return false;
  if (deviceId.length() && !event.deviceId.equalsIgnoreCase(deviceId)) return false;
  if (event.protocolId == OpenRfProtocol::GIG_2G &&
      expectedChannel != TWO_GIG_UNKNOWN_CHANNEL &&
      event.channel != expectedChannel) return false;
  if (command.length() && !event.command.equalsIgnoreCase(command)) return false;
  const bool packetCodeIsIdentity = event.protocolId == OpenRfProtocol::GIG_2G ||
                                    protocol.equalsIgnoreCase("2GIG");
  if (matchCode && !packetCodeIsIdentity && code.length() && !event.code.equalsIgnoreCase(code)) return false;
  return true;
}
