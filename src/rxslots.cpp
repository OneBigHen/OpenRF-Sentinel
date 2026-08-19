#include <Arduino.h>
#include <LittleFS.h>
#include "rxslots.h"
#include "event_dedup.h"
#include "radio.h"
#include "runtime_guard.h"
#include "scratch.h"
#include "two_gig_event.h"
#include "universal_decoder.h"

#ifdef ESP32
#include <sys/stat.h>
#endif

namespace {
constexpr uint32_t MAGIC_V3 = 0x52585033UL; // RXP3
constexpr uint32_t MAGIC_V2 = 0x52585032UL; // RXP2
constexpr uint8_t VERSION_V3 = 3;
constexpr uint16_t GENERIC_LOCKOUT_MS = 700;
constexpr uint32_t LEARN_WINDOW_MS = 30000;

struct HeaderV3 {
  uint32_t magic;
  uint8_t version;
  uint8_t enabled;
  uint8_t matchCode;
  // V3 used this byte as reserved. New records persist the 2GIG channel
  // here without changing the on-disk size; legacy 2GIG records use 0xFF
  // in memory until the first valid observation binds their channel.
  uint8_t channel;
  uint8_t symbolCount;
  uint16_t pulseLengthUs;
  char name[33];
  char protocol[25];
  char deviceId[25];
  char command[17];
  char code[25];
};

struct HeaderV2 {
  uint32_t magic;
  uint8_t version;
  uint8_t enabled;
  uint8_t protocol;
  uint8_t symbolCount;
  uint64_t code;
  uint16_t pulseLengthUs;
  char name[33];
};

uint32_t lastSequence = 0;
uint32_t lastMatchedAt[OPENRF_RX_SLOT_COUNT + 1] = {};
TwoGigDedupState twoGigDedup[OPENRF_RX_SLOT_COUNT + 1] = {};
uint32_t matchCounts[OPENRF_RX_SLOT_COUNT + 1] = {};
float lastRssi[OPENRF_RX_SLOT_COUNT + 1] = {};
uint8_t lastQuality[OPENRF_RX_SLOT_COUNT + 1] = {};
uint8_t lastChannel[OPENRF_RX_SLOT_COUNT + 1] = {};
uint8_t lastEvent[OPENRF_RX_SLOT_COUNT + 1] = {};
bool lastContactOpen[OPENRF_RX_SLOT_COUNT + 1] = {};
bool lastReedOpen[OPENRF_RX_SLOT_COUNT + 1] = {};
bool lastAlarm[OPENRF_RX_SLOT_COUNT + 1] = {};
bool lastTamper[OPENRF_RX_SLOT_COUNT + 1] = {};
bool lastBatteryLow[OPENRF_RX_SLOT_COUNT + 1] = {};
bool lastHeartbeat[OPENRF_RX_SLOT_COUNT + 1] = {};
uint32_t lastSeenMs[OPENRF_RX_SLOT_COUNT + 1] = {};
SecurityState securityStates[OPENRF_RX_SLOT_COUNT + 1] = {};
SecurityContactState previousContactStates[OPENRF_RX_SLOT_COUNT + 1] = {};
bool stateTransitions[OPENRF_RX_SLOT_COUNT + 1] = {};
uint8_t learningSlot = 0;
String learningName;
String learnState = "idle";
bool verifying = false;
bool candidateReady = false;
DecodedRFEvent candidateEvent;
uint32_t learningStartedMs = 0;

String path(uint8_t slot) { return "/rxslot" + String(slot) + ".bin"; }
bool valid(uint8_t slot) { return slot >= 1 && slot <= OPENRF_RX_SLOT_COUNT; }
bool pathExistsQuiet(const String& filename) {
#ifdef ESP32
  struct stat info{};
  const String mountedPath = "/littlefs" + filename;
  return ::stat(mountedPath.c_str(), &info) == 0;
#else
  return LittleFS.exists(filename);
#endif
}
void copyText(char* dst, size_t size, const String& value) {
  value.substring(0, size - 1).toCharArray(dst, size);
}
String hexCode(uint64_t code, uint8_t minDigits = 1) {
  char buffer[19];
  const uint32_t hi = static_cast<uint32_t>(code >> 32);
  const uint32_t lo = static_cast<uint32_t>(code);
  if (hi) snprintf(buffer, sizeof(buffer), "%08X%08X", hi, lo);
  else snprintf(buffer, sizeof(buffer), "%08X", lo);
  String s(buffer);
  while (s.length() > minDigits && s[0] == '0') s.remove(0, 1);
  while (s.length() < minDigits) s = "0" + s;
  return s;
}

bool writeHeader(uint8_t slot, const HeaderV3& h) {
  const String tmp = path(slot) + ".tmp";
  File f = LittleFS.open(tmp, "w");
  if (!f) return false;
  const bool ok = f.write(reinterpret_cast<const uint8_t*>(&h), sizeof(h)) == sizeof(h);
  f.close();
  if (!ok) { LittleFS.remove(tmp); return false; }
  const String destination = path(slot);
  if (pathExistsQuiet(destination)) LittleFS.remove(destination);
  return LittleFS.rename(tmp, destination);
}

bool migrateV2(uint8_t slot, const HeaderV2& old, HeaderV3& h) {
  if (old.magic != MAGIC_V2 || old.version != 2 || !old.symbolCount) return false;
  h = HeaderV3{};
  h.magic = MAGIC_V3; h.version = VERSION_V3; h.enabled = old.enabled;
  const bool isTwoGig = static_cast<OpenRfProtocol>(old.protocol) == OpenRfProtocol::GIG_2G;
  const TwoGigRawFields raw = twoGigExtractRaw(old.code);
  h.matchCode = isTwoGig ? 0 : 1;
  h.channel = isTwoGig ? raw.channel : 0;
  h.symbolCount = old.symbolCount;
  h.pulseLengthUs = old.pulseLengthUs;
  copyText(h.name, sizeof(h.name), String(old.name));
  copyText(h.protocol, sizeof(h.protocol), protocolName(static_cast<OpenRfProtocol>(old.protocol)));
  const String code = hexCode(old.code);
  copyText(h.deviceId, sizeof(h.deviceId), isTwoGig ? hexCode(raw.deviceId, 5) : code);
  copyText(h.code, sizeof(h.code), code);
  return writeHeader(slot, h);
}

bool readHeader(uint8_t slot, HeaderV3& h) {
  if (!valid(slot)) return false;
  const String filename = path(slot);
  if (!pathExistsQuiet(filename)) return false;
  File f = LittleFS.open(filename, "r");
  if (!f) return false;
  uint32_t magic = 0; f.read(reinterpret_cast<uint8_t*>(&magic), sizeof(magic)); f.seek(0);
  bool ok = false;
  if (magic == MAGIC_V3 && f.size() == sizeof(HeaderV3)) {
    ok = f.read(reinterpret_cast<uint8_t*>(&h), sizeof(h)) == sizeof(h) &&
         h.version == VERSION_V3 && h.protocol[0];
    if (ok && String(h.protocol).equalsIgnoreCase("2GIG") && h.channel == 0) {
      h.channel = TWO_GIG_UNKNOWN_CHANNEL;
    }
  } else if (magic == MAGIC_V2 && f.size() == sizeof(HeaderV2)) {
    HeaderV2 old{};
    ok = f.read(reinterpret_cast<uint8_t*>(&old), sizeof(old)) == sizeof(old);
    f.close();
    return ok && migrateV2(slot, old, h);
  }
  f.close(); return ok;
}

bool duplicateExists(uint8_t exceptSlot, const DecodedRFEvent& d) {
  for (uint8_t i = 1; i <= OPENRF_RX_SLOT_COUNT; i++) {
    if (i == exceptSlot) continue;
    HeaderV3 h{};
    if (readHeader(i, h) && decodedEventMatches(d, h.protocol, h.deviceId, h.command,
                                                h.code, h.matchCode, h.channel)) return true;
  }
  return false;
}

bool saveDecoded(uint8_t slot, const String& name, const DecodedRFEvent& d) {
  if (!valid(slot) || !d.valid || duplicateExists(slot, d)) return false;
  HeaderV3 h{};
  h.magic = MAGIC_V3; h.version = VERSION_V3; h.enabled = 1;
  // The 2GIG event/status and CRC change between open, close, and heartbeat.
  // Match its stable device identity instead of one exact packet.
  h.matchCode = d.protocolId == OpenRfProtocol::GIG_2G ? 0 : 1;
  h.channel = d.protocolId == OpenRfProtocol::GIG_2G ? d.channel : 0;
  h.symbolCount = d.symbolCount; h.pulseLengthUs = d.pulseLengthUs;
  copyText(h.name, sizeof(h.name), name.length() ? name : ("RX Slot " + String(slot)));
  copyText(h.protocol, sizeof(h.protocol), d.protocol);
  copyText(h.deviceId, sizeof(h.deviceId), d.deviceId);
  // 2GIG state changes reuse the same device code. Match the identity/code,
  // not the event text, so open/closed/tamper packets all reach HA.
  copyText(h.command, sizeof(h.command), d.protocolId == OpenRfProtocol::GIG_2G ? "" : d.command);
  copyText(h.code, sizeof(h.code), d.code);
  const bool saved = writeHeader(slot, h);
  if (saved) {
    securityStates[slot] = SecurityState{};
    previousContactStates[slot] = SecurityContactState::UNKNOWN;
    stateTransitions[slot] = false;
  }
  return saved;
}
}

bool __attribute__((weak)) mqttPublishRxSlotEvent(uint8_t, const RxSlotInfo&) { return false; }

void rxSlotsBegin() {
  Serial.print(F("Universal RX slots loaded: ")); Serial.println(rxSlotCountUsed());
}

void rxSlotsLoop() {
  if (learningSlot) {
    if (millis() - learningStartedMs >= LEARN_WINDOW_MS &&
        Radio.getLearnCaptureInfo().state == LearnState::WAITING_FOR_SIGNAL) {
      learnState = verifying ? "verify_unsupported" : "unsupported_protocol";
      learningSlot = 0; learningName = ""; verifying = false;
      Radio.discardLearnCapture();
      return;
    }
    const LearnCaptureInfo capture = Radio.getLearnCaptureInfo();
    if (capture.state == LearnState::PREVIEW_READY && capture.available) {
      const uint16_t count = Radio.copyLearnRaw(openrfScratch, OPENRF_MAX_RAW_PULSES);
      Radio.noteDecoderAttempt();
      const DecodedRFEvent decoded = universalDecode(openrfScratch, count);
      if (decoded.valid && decoded.protocolId == OpenRfProtocol::GIG_2G) {
        Radio.noteCrcValid2Gig(decoded.numericCode, decoded.repeats);
      }
      if (!decoded.valid) {
        // Keep the registration window alive. Close-range 2GIG sensors can
        // produce short/AGC-distorted repeats before a complete packet.
        Radio.discardLearnCapture();
        if (millis() - learningStartedMs < LEARN_WINDOW_MS && Radio.startLearning()) {
          learnState = verifying ? "verifying" : "waiting_for_signal";
          return;
        }
        learnState = verifying ? "verify_unsupported" : "unsupported_protocol";
        learningSlot = 0; learningName = ""; verifying = false;
        return;
      }
      if (verifying) {
        HeaderV3 existing{};
        const bool sameSensor = readHeader(learningSlot, existing) &&
            decodedEventMatches(decoded, existing.protocol, existing.deviceId, "", existing.code,
                                 existing.matchCode, existing.channel);
        learnState = sameSensor ? "verified" : "verify_mismatch";
        Serial.print(F("RX verify slot ")); Serial.print(learningSlot);
        Serial.println(sameSensor ? F(" matched") : F(" mismatch"));
        learningSlot = 0; learningName = ""; verifying = false;
        Radio.discardLearnCapture(); return;
      }
      if (!candidateReady) {
        if (duplicateExists(learningSlot, decoded)) {
          learnState = "duplicate_code"; learningSlot = 0; learningName = "";
          Radio.discardLearnCapture(); return;
        }
        candidateEvent = decoded;
        candidateReady = true;
        learnState = "waiting_for_verification";
        Serial.print(F("RX candidate slot ")); Serial.print(learningSlot);
        Serial.print(F(" protocol=")); Serial.print(decoded.protocol);
        Serial.print(F(" device=")); Serial.println(decoded.deviceId);
        Radio.discardLearnCapture();
        if (millis() - learningStartedMs < LEARN_WINDOW_MS && Radio.startLearning()) return;
        learnState = "timeout"; learningSlot = 0; learningName = ""; candidateReady = false;
        return;
      }

      const bool sameIdentity = decoded.protocol == candidateEvent.protocol &&
          decoded.deviceId.equalsIgnoreCase(candidateEvent.deviceId) &&
          decoded.channel == candidateEvent.channel;
      if (!sameIdentity) {
        learnState = "verify_mismatch";
        Serial.print(F("RX candidate mismatch: expected device=")); Serial.print(candidateEvent.deviceId);
        Serial.print(F(" observed=")); Serial.println(decoded.deviceId);
        Radio.discardLearnCapture();
        if (millis() - learningStartedMs < LEARN_WINDOW_MS && Radio.startLearning()) return;
        learnState = "timeout"; learningSlot = 0; learningName = ""; candidateReady = false;
        return;
      }

      // 345 MHz contacts repeat the same transition packet several times.
      // Two independently captured CRC-valid packets with the same stable
      // protocol/channel/device identity are sufficient for enrollment; the
      // changing contact state is tracked after enrollment, not required as
      // proof that the physical transmitter exists.
      const uint8_t completedSlot = learningSlot;
      const bool ok = saveDecoded(completedSlot, learningName, candidateEvent);
      learnState = ok ? "saved" : "save_error";
      Serial.print(F("RX learn slot ")); Serial.print(completedSlot);
      Serial.print(ok ? F(" saved: ") : F(" failed: "));
      Serial.print(candidateEvent.protocol); Serial.print(F(" device=")); Serial.println(candidateEvent.deviceId);
      learningSlot = 0; learningName = ""; verifying = false; candidateReady = false; Radio.discardLearnCapture();
      if (ok) mqttPublishDiscovery();
    }
    return;
  }

  const RawFrameInfo frame = Radio.getLastFrameInfo();
  if (!frame.available || frame.sequence == lastSequence) return;
  lastSequence = frame.sequence;
  const uint16_t count = Radio.copyLastRaw(openrfScratch, OPENRF_MAX_RAW_PULSES);
  if (!count) return;
  Radio.noteDecoderAttempt();
  const DecodedRFEvent decoded = universalDecode(openrfScratch, count);
  if (!decoded.valid) return;
  if (decoded.protocolId == OpenRfProtocol::GIG_2G) {
    Radio.noteCrcValid2Gig(decoded.numericCode, decoded.repeats);
  }

  for (uint8_t slot = 1; slot <= OPENRF_RX_SLOT_COUNT; slot++) {
    HeaderV3 h{};
    if (!readHeader(slot, h) || !h.enabled) continue;
    if (!decodedEventMatches(decoded, h.protocol, h.deviceId, h.command, h.code,
                             h.matchCode, h.channel)) continue;
    if (decoded.protocolId == OpenRfProtocol::GIG_2G &&
        h.channel == TWO_GIG_UNKNOWN_CHANNEL) {
      h.channel = decoded.channel;
      if (!writeHeader(slot, h)) {
        Serial.print(F("RX slot channel migration failed for slot "));
        Serial.println(slot);
        continue;
      }
    }
    const uint8_t decodedPacketCount = decoded.repeats ? decoded.repeats : 1;
    Radio.noteLearnedSlotMatches(decodedPacketCount);
    const uint32_t nowMs = millis();
    if (decoded.protocolId == OpenRfProtocol::GIG_2G) {
      // Apply every integrity-valid observation before duplicate suppression.
      // Repeats refresh last_seen; only a semantic change counts as a
      // transition, so heartbeat packets cannot invert state or hide a close.
      const SecurityStateUpdate stateUpdate =
          securityApplyObservation(securityStates[slot], decoded.contactOpen, nowMs);
      previousContactStates[slot] = stateUpdate.previous;
      stateTransitions[slot] = stateUpdate.transitioned;
      securityStates[slot].reedOpen = decoded.reedOpen;
      securityStates[slot].alarm = decoded.alarm;
      securityStates[slot].tamper = decoded.tamper;
      securityStates[slot].batteryLow = decoded.batteryLow;
      securityStates[slot].heartbeat = decoded.heartbeat;
      securityStates[slot].statusByteKnown = true;
      securityStates[slot].statusByte = decoded.statusByte;
      securityStates[slot].channel = decoded.channel;
      securityStates[slot].lastRssiDbm = frame.rssiDbm;
      securityStates[slot].lastQuality = decoded.quality;
      lastContactOpen[slot] = securityStates[slot].contactOpen;
      lastReedOpen[slot] = decoded.reedOpen;
      lastAlarm[slot] = decoded.alarm; lastTamper[slot] = decoded.tamper;
      lastBatteryLow[slot] = decoded.batteryLow; lastHeartbeat[slot] = decoded.heartbeat;
      lastSeenMs[slot] = nowMs;
      const TwoGigEventKey key{
          static_cast<uint32_t>((decoded.numericCode >> 24) & 0xFFFFF),
          decoded.channel, decoded.event};
      if (twoGigShouldSuppress(twoGigDedup[slot], key, nowMs,
                               OPENRF_2GIG_DEDUP_WINDOW_MS)) {
        Radio.noteDuplicatePacketsSuppressed(decodedPacketCount);
        return;
      }
      twoGigRememberPublished(twoGigDedup[slot], key, nowMs);
      if (decodedPacketCount > 1) {
        Radio.noteDuplicatePacketsSuppressed(decodedPacketCount - 1);
      }
    } else {
      if (nowMs - lastMatchedAt[slot] < GENERIC_LOCKOUT_MS) {
        Radio.noteDuplicatePacketsSuppressed(decodedPacketCount);
        return;
      }
      lastMatchedAt[slot] = nowMs;
      if (decodedPacketCount > 1) {
        Radio.noteDuplicatePacketsSuppressed(decodedPacketCount - 1);
      }
    }
    matchCounts[slot]++;
    lastRssi[slot] = frame.rssiDbm; lastQuality[slot] = decoded.quality;
    lastChannel[slot] = decoded.channel; lastEvent[slot] = decoded.event;
    lastContactOpen[slot] = decoded.contactOpen; lastReedOpen[slot] = decoded.reedOpen;
    lastAlarm[slot] = decoded.alarm; lastTamper[slot] = decoded.tamper;
    lastBatteryLow[slot] = decoded.batteryLow; lastHeartbeat[slot] = decoded.heartbeat;
    lastSeenMs[slot] = nowMs;
    const RxSlotInfo info = rxSlotGetInfo(slot);
    Serial.print(F("RX universal match: slot ")); Serial.print(slot);
    Serial.print(F(", ")); Serial.print(decoded.protocol);
    Serial.print(F(", device=")); Serial.print(decoded.deviceId);
    Serial.print(F(", command=")); Serial.println(decoded.command);
    if (mqttPublishRxSlotEvent(slot, info)) Radio.noteMqttEventPublished();
    return;
  }
}

bool rxSlotStartLearn(uint8_t slot, const String& name) {
  if (!valid(slot) || learningSlot || verifying || !Radio.startLearning()) return false;
  learningSlot = slot; learningName = name.length() ? name : ("RX Slot " + String(slot));
  learningStartedMs = millis(); candidateReady = false; candidateEvent = DecodedRFEvent{};
  learnState = "waiting_for_signal"; return true;
}
bool rxSlotStartVerify(uint8_t slot) {
  HeaderV3 existing{};
  if (!valid(slot) || learningSlot || verifying || !readHeader(slot, existing) || !Radio.startLearning()) return false;
  learningSlot = slot; learningName = ""; verifying = true; candidateReady = false;
  learningStartedMs = millis(); learnState = "verifying"; return true;
}
bool rxSlotDelete(uint8_t slot) {
  if (!valid(slot)) return false;
  const bool removed = !pathExistsQuiet(path(slot)) || LittleFS.remove(path(slot));
  if (removed) {
    securityStates[slot] = SecurityState{};
    previousContactStates[slot] = SecurityContactState::UNKNOWN;
    stateTransitions[slot] = false;
  }
  return removed;
}
bool rxSlotRename(uint8_t slot, const String& name) {
  HeaderV3 h{}; if (!readHeader(slot, h)) return false;
  copyText(h.name, sizeof(h.name), name.length() ? name : ("RX Slot " + String(slot)));
  return writeHeader(slot, h);
}
bool rxSlotSetEnabled(uint8_t slot, bool enabled) {
  HeaderV3 h{}; if (!readHeader(slot, h)) return false; h.enabled = enabled ? 1 : 0; return writeHeader(slot, h);
}
RxSlotInfo rxSlotGetInfo(uint8_t slot) {
  RxSlotInfo info{}; info.id = slot; HeaderV3 h{};
  if (!readHeader(slot, h)) { info.name = "RX Slot " + String(slot); return info; }
  info.used = true; info.enabled = h.enabled; info.name = h.name;
  info.protocol = h.protocol; info.deviceId = h.deviceId; info.command = h.command; info.code = h.code;
  info.matchCode = h.matchCode; info.symbolCount = h.symbolCount;
  info.pulseLengthUs = h.pulseLengthUs; info.matchCount = matchCounts[slot];
  info.lastRssi = lastRssi[slot]; info.lastQuality = lastQuality[slot];
  if (info.protocol.equalsIgnoreCase("2GIG") && securityStates[slot].known) {
    info.lastRssi = securityStates[slot].lastRssiDbm;
    info.lastQuality = securityStates[slot].lastQuality;
  }
  info.channel = h.channel != TWO_GIG_UNKNOWN_CHANNEL ? h.channel : lastChannel[slot];
  info.event = lastEvent[slot];
  info.statusByteKnown = securityStates[slot].statusByteKnown &&
                         info.protocol.equalsIgnoreCase("2GIG");
  info.statusByte = info.statusByteKnown ? securityStates[slot].statusByte : 0;
  info.contactOpen = lastContactOpen[slot]; info.reedOpen = lastReedOpen[slot];
  info.alarm = lastAlarm[slot]; info.tamper = lastTamper[slot];
  info.batteryLow = lastBatteryLow[slot]; info.heartbeat = lastHeartbeat[slot];
  info.stateKnown = securityStates[slot].known && info.protocol.equalsIgnoreCase("2GIG");
  info.contactState = info.stateKnown
      ? (securityStates[slot].contactOpen ? SecurityContactState::OPEN
                                          : SecurityContactState::CLOSED)
      : SecurityContactState::UNKNOWN;
  info.previousContactState = previousContactStates[slot];
  info.stateTransition = stateTransitions[slot];
  info.lastTransitionMs = securityStates[slot].lastTransitionMs;
  info.transitionCount = securityStates[slot].transitionCount;
  info.lastSeenMs = info.stateKnown ? securityStates[slot].lastSeenMs : lastSeenMs[slot];
  return info;
}
uint8_t rxSlotCountUsed() {
  uint8_t n = 0;
  for (uint8_t i = 1; i <= OPENRF_RX_SLOT_COUNT; i++) {
    HeaderV3 h{};
    if (readHeader(i, h)) n++;
    runtimeGuardFeed();
    yield();
  }
  return n;
}
const char* rxSlotLearnState() { return learnState.c_str(); }
uint8_t rxSlotLearningId() { return learningSlot; }
