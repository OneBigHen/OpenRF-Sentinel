#include <Arduino.h>

#include <algorithm>
#include <cstring>

#include "analyzer.h"
#include "radio.h"
#include "runtime_guard.h"
#include "rxslots.h"
#include "scan.h"

namespace {
ScanStatus status;
ScanResult results[OPENRF_MAX_SCAN_FREQUENCIES];
String lastError;
bool cancelRequested = false;
uint32_t currentStartedMs = 0;
uint32_t analyzerSequenceAtStart = 0;
uint32_t analyzerDecodedAtStart = 0;
uint32_t analyzerUnknownAtStart = 0;

void copyText(char* destination, size_t capacity, const char* source) {
  if (!destination || capacity == 0) return;
  std::strncpy(destination, source ? source : "", capacity - 1);
  destination[capacity - 1] = '\0';
}

void bumpSequence() {
  status.sequence++;
  if (status.sequence == 0) status.sequence = 1;
}

void setMessage(const char* message) {
  copyText(status.message, sizeof(status.message), message);
}

void resetResults() {
  for (uint8_t i = 0; i < OPENRF_MAX_SCAN_FREQUENCIES; ++i) {
    results[i] = ScanResult{};
    results[i].index = i;
  }
}

void finishCurrentResult() {
  if (status.currentIndex >= OPENRF_MAX_SCAN_FREQUENCIES ||
      status.currentIndex >= status.plan.count) return;

  const uint32_t now = millis();
  const AnalyzerSnapshot analyzer = analyzerGetSnapshot();
  const LearnCaptureInfo capture = Radio.getLearnCaptureInfo();
  ScanResult& result = results[status.currentIndex];
  result.available = true;
  result.index = status.currentIndex;
  result.frequencyMHz = status.plan.frequenciesMHz[status.currentIndex];
  result.dwellMs = now - currentStartedMs;
  result.analyzerSequence = analyzer.sequence;
  result.candidateFrames = analyzer.sequence >= analyzerSequenceAtStart
      ? analyzer.sequence - analyzerSequenceAtStart : 0;
  result.noiseFloorDbm = capture.noiseFloorDbm;
  result.decodedFrames = analyzer.decodedFrames >= analyzerDecodedAtStart
      ? analyzer.decodedFrames - analyzerDecodedAtStart : 0;
  result.unknownFrames = analyzer.unknownFrames >= analyzerUnknownAtStart
      ? analyzer.unknownFrames - analyzerUnknownAtStart : 0;

  const bool analyzerMatchesFrequency = analyzer.available &&
      scanPlanFrequencyNear(analyzer.frequencyMHz, result.frequencyMHz) &&
      analyzer.capturedAtMs >= currentStartedMs;
  result.signalSeen = result.candidateFrames > 0 && analyzerMatchesFrequency;
  if (!result.signalSeen) {
    copyText(result.status, sizeof(result.status), "quiet");
    copyText(result.message, sizeof(result.message), "No validated RF burst in this dwell");
  } else {
    result.accepted = analyzer.accepted;
    result.rssiDbm = analyzer.rssiDbm;
    result.pulseCount = analyzer.pulseCount;
    result.durationUs = analyzer.durationUs;
    result.repeatCount = analyzer.frameCount;
    result.quality = analyzer.quality;
    copyText(result.protocol, sizeof(result.protocol), analyzer.protocol.c_str());
    copyText(result.encoding, sizeof(result.encoding), analyzer.encoding.c_str());
    if (analyzer.accepted && analyzer.protocol != "Unknown") {
      copyText(result.status, sizeof(result.status), "candidate");
      copyText(result.message, sizeof(result.message),
               "Signal candidate; verify before promoting to a device");
    } else {
      copyText(result.status, sizeof(result.status), "unknown");
      copyText(result.message, sizeof(result.message),
               "Signal detected, but no trusted decoder identity was proven");
    }
  }
  status.completedCount = status.currentIndex + 1;
  status.currentRemainingMs = 0;
  Radio.discardLearnCapture();
  bumpSequence();
}

bool homeReady() {
  const RadioStatus radio = Radio.getStatus();
  status.homeProfileVerified = radio.homeProfileVerified && radio.twoGigMonitoring &&
                               !radio.restorePending && !radio.temporaryMode;
  return status.homeProfileVerified;
}

bool openCurrentBand() {
  if (status.currentIndex >= status.plan.count) return false;
  Radio.discardLearnCapture();
  const AnalyzerSnapshot analyzer = analyzerGetSnapshot();
  analyzerSequenceAtStart = analyzer.sequence;
  analyzerDecodedAtStart = analyzer.decodedFrames;
  analyzerUnknownAtStart = analyzer.unknownFrames;
  currentStartedMs = millis();
  status.currentRemainingMs = status.plan.dwellMs;
  status.state = ScanState::Running;
  setMessage("Receive-only scan window open");
  bumpSequence();
  if (Radio.beginCaptureAtFrequency(status.plan.frequenciesMHz[status.currentIndex],
                                    status.plan.dwellMs,
                                    "Passive discovery scan")) {
    return true;
  }

  lastError = "radio_busy_or_profile_failed";
  Radio.returnToTwoGig();
  if (homeReady()) {
    status.state = ScanState::Error;
    setMessage("Radio could not open the requested scan window; 345 MHz door monitoring is active");
  } else {
    status.state = ScanState::Restoring;
    setMessage("Scan could not open; waiting for verified 345 MHz restoration");
  }
  bumpSequence();
  return false;
}

void finishScan(ScanState terminalState, const char* message) {
  status.state = terminalState;
  status.currentRemainingMs = 0;
  setMessage(message);
  cancelRequested = false;
  status.homeProfileVerified = homeReady();
  bumpSequence();
}
}  // namespace

const char* scanStateName(ScanState state) {
  switch (state) {
    case ScanState::Idle: return "idle";
    case ScanState::Starting: return "starting";
    case ScanState::Running: return "running";
    case ScanState::Restoring: return "restoring";
    case ScanState::Complete: return "complete";
    case ScanState::Cancelled: return "cancelled";
    case ScanState::Error: return "error";
  }
  return "unknown";
}

void scanBegin() {
  status = ScanStatus{};
  status.state = ScanState::Idle;
  status.receiveOnly = true;
  setMessage("Ready for an explicit receive-only scan");
  resetResults();
  lastError = "";
}

void scanClearResults() {
  resetResults();
  status.completedCount = 0;
  if (status.state == ScanState::Complete || status.state == ScanState::Cancelled ||
      status.state == ScanState::Error) {
    status.state = ScanState::Idle;
    setMessage("Ready for an explicit receive-only scan");
  }
  bumpSequence();
}

bool scanStart(const ScanPlan& plan, const char* label) {
  if (scanIsActive()) {
    lastError = "scan_already_active";
    return false;
  }
  const ScanPlanError validation = validateScanPlan(plan);
  if (validation != ScanPlanError::None) {
    lastError = scanPlanErrorName(validation);
    return false;
  }
  if (rxSlotLearningId() != 0 || Radio.isTemporaryOperationActive()) {
    lastError = "radio_busy_with_another_operation";
    return false;
  }
  if (!homeReady()) {
    lastError = "home_profile_not_verified";
    return false;
  }

  status = ScanStatus{};
  status.state = ScanState::Starting;
  status.plan = plan;
  status.receiveOnly = true;
  copyText(status.label, sizeof(status.label), label && *label
      ? label : "Passive discovery scan");
  setMessage("Preparing receive-only scan");
  resetResults();
  cancelRequested = false;
  lastError = "";
  status.homeProfileVerified = homeReady();
  bumpSequence();
  return openCurrentBand();
}

bool scanCancel() {
  if (!scanIsActive()) {
    lastError = "no_scan_active";
    return false;
  }
  cancelRequested = true;
  setMessage("Cancellation requested; restoring the 345 MHz home receiver");
  bumpSequence();
  return true;
}

bool scanIsActive() {
  return status.state == ScanState::Starting || status.state == ScanState::Running ||
         status.state == ScanState::Restoring;
}

void scanLoop() {
  if (!scanIsActive()) return;
  runtimeGuardFeed();

  if (status.state == ScanState::Running) {
    const uint32_t elapsed = millis() - currentStartedMs;
    status.currentRemainingMs = elapsed < status.plan.dwellMs
        ? status.plan.dwellMs - elapsed : 0;

    if (cancelRequested && Radio.isTemporaryOperationActive()) {
      Radio.cancelTemporaryOperation();
    }

    const RadioStatus radio = Radio.getStatus();
    if (radio.temporaryMode && !radio.restorePending) return;

    finishCurrentResult();
    if (!homeReady()) {
      status.state = ScanState::Restoring;
      setMessage("Scan window ended; waiting for verified 345 MHz restoration");
      Radio.returnToTwoGig();
      bumpSequence();
      return;
    }
    if (cancelRequested) {
      finishScan(ScanState::Cancelled, "Scan cancelled; 345 MHz door monitoring is active");
      return;
    }
    if (status.currentIndex + 1 >= status.plan.count) {
      finishScan(ScanState::Complete,
                 "Scan complete; 345 MHz door monitoring is active");
      return;
    }
    status.currentIndex++;
    openCurrentBand();
    return;
  }

  if (status.state == ScanState::Restoring) {
    if (!homeReady()) {
      Radio.returnToTwoGig();
      return;
    }
    finishScan(cancelRequested ? ScanState::Cancelled : ScanState::Error,
               cancelRequested ? "Scan cancelled; 345 MHz door monitoring is active"
                                : "Scan stopped while restoring the home receiver");
  }
}

ScanStatus scanGetStatus() {
  ScanStatus copy = status;
  if (copy.state == ScanState::Running) {
    const uint32_t elapsed = millis() - currentStartedMs;
    copy.currentRemainingMs = elapsed < copy.plan.dwellMs
        ? copy.plan.dwellMs - elapsed : 0;
  }
  copy.homeProfileVerified = homeReady();
  return copy;
}

bool scanGetResult(uint8_t index, ScanResult& result) {
  if (index >= OPENRF_MAX_SCAN_FREQUENCIES || !results[index].available) return false;
  result = results[index];
  return true;
}

const char* scanLastError() {
  return lastError.c_str();
}
