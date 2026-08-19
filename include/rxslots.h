#pragma once
#include <Arduino.h>
#include "security_state.h"

constexpr uint8_t OPENRF_RX_SLOT_COUNT = 10;

struct RxSlotInfo {
  uint8_t id = 0;
  bool used = false;
  bool enabled = true;
  String name;
  String protocol;
  String deviceId;
  String command;
  String code;
  bool matchCode = true;
  uint8_t symbolCount = 0;
  uint16_t pulseLengthUs = 0;
  uint32_t matchCount = 0;
  float lastRssi = -127.0F;
  uint8_t lastQuality = 0;
  uint8_t channel = 0;
  uint8_t event = 0;
  bool statusByteKnown = false;
  uint8_t statusByte = 0;
  bool contactOpen = false;
  bool reedOpen = false;
  bool alarm = false;
  bool tamper = false;
  bool batteryLow = false;
  bool heartbeat = false;
  SecurityContactState contactState = SecurityContactState::UNKNOWN;
  SecurityContactState previousContactState = SecurityContactState::UNKNOWN;
  bool stateKnown = false;
  bool stateTransition = false;
  uint32_t lastTransitionMs = 0;
  uint32_t transitionCount = 0;
  uint32_t lastSeenMs = 0;
};

void rxSlotsBegin();
void rxSlotsLoop();
bool rxSlotStartLearn(uint8_t slot, const String& name);
bool rxSlotStartVerify(uint8_t slot);
bool rxSlotDelete(uint8_t slot);
bool rxSlotRename(uint8_t slot, const String& name);
bool rxSlotSetEnabled(uint8_t slot, bool enabled);
RxSlotInfo rxSlotGetInfo(uint8_t slot);
uint8_t rxSlotCountUsed();
const char* rxSlotLearnState();
uint8_t rxSlotLearningId();

bool mqttPublishRxSlotEvent(uint8_t slot, const RxSlotInfo& info);
void mqttPublishDiscovery();
