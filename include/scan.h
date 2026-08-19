#pragma once

#include <Arduino.h>

#include "scan_policy.h"

enum class ScanState : uint8_t {
  Idle,
  Starting,
  Running,
  Restoring,
  Complete,
  Cancelled,
  Error,
};

const char* scanStateName(ScanState state);

struct ScanResult {
  bool available = false;
  bool signalSeen = false;
  bool accepted = false;
  uint8_t index = 0;
  float frequencyMHz = 0.0F;
  uint32_t dwellMs = 0;
  uint32_t candidateFrames = 0;
  float rssiDbm = -127.0F;
  float noiseFloorDbm = -127.0F;
  uint16_t pulseCount = 0;
  uint32_t durationUs = 0;
  uint8_t repeatCount = 0;
  uint8_t quality = 0;
  uint32_t decodedFrames = 0;
  uint32_t unknownFrames = 0;
  uint32_t analyzerSequence = 0;
  char status[20] = "quiet";
  char protocol[24] = "";
  char encoding[32] = "";
  char message[64] = "";
};

struct ScanStatus {
  ScanState state = ScanState::Idle;
  ScanPlan plan;
  uint8_t currentIndex = 0;
  uint8_t completedCount = 0;
  uint32_t currentRemainingMs = 0;
  uint32_t sequence = 0;
  bool receiveOnly = true;
  bool homeProfileVerified = false;
  char label[33] = "";
  char message[96] = "";
};

void scanBegin();
void scanLoop();

bool scanStart(const ScanPlan& plan, const char* label = "Passive discovery scan");
bool scanCancel();
bool scanIsActive();
void scanClearResults();
ScanStatus scanGetStatus();
bool scanGetResult(uint8_t index, ScanResult& result);
const char* scanLastError();
