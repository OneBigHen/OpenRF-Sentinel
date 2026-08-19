#pragma once

#include <Arduino.h>

constexpr uint16_t OPENRF_MAX_RAW_PULSES = 2000;
constexpr uint8_t OPENRF_CC1101_PROBE_SAMPLES = 5;

enum class RadioMode : uint8_t { OFFLINE, IDLE, RX, TX, ERROR };

enum class RadioProfile : uint8_t {
  TwoGig345,
  Fan433,
  Generic,
};

struct RadioProfileConfig {
  float frequencyMHz;
  float bitRateKbps;
  float rxBandwidthKHz;
  float frequencyDeviationKHz;
  bool ookEnabled;
  int outputPowerDbm;
  uint8_t preambleBits;
  RadioMode mode;
};

enum class LearnState : uint8_t { IDLE, WAITING_FOR_SIGNAL, PREVIEW_READY, ACCEPTED_RAM };

struct RawFrameInfo {
  bool available = false;
  uint32_t sequence = 0;
  uint16_t pulseCount = 0;
  uint32_t durationUs = 0;
  float rssiDbm = -127.0F;
  uint32_t receivedAtMs = 0;
};

struct LearnCaptureInfo {
  LearnState state = LearnState::IDLE;
  bool available = false;
  uint32_t sequence = 0;
  uint16_t pulseCount = 0;
  uint32_t durationUs = 0;
  float rssiDbm = -127.0F;
  float noiseFloorDbm = -127.0F;
  float frequencyMHz = 345.0F;
  uint32_t capturedAtMs = 0;
  uint32_t rejectedDuringLearn = 0;
  String lastRejectReason;
};

struct FanCommand {
  uint8_t slot = 0;
  const int16_t* pulses = nullptr;
  uint16_t pulseCount = 0;
  uint8_t repeats = 1;
  bool valid = false;
};

struct FanCommandResult {
  bool success = false;
  String message;
  uint32_t twoGigUnavailableMs = 0;
};

struct RadioOperationResult {
  bool success = false;
  bool restored = false;
  bool workSucceeded = false;
  String name;
  String message;
  float frequencyMHz = 0.0F;
  uint32_t homeUnavailableMs = 0;
  uint32_t completedAtMs = 0;
};

struct RadioDiagnostics {
  uint32_t gpioEdgesObserved = 0;
  uint32_t completedRawBursts = 0;
  uint32_t shortDurationRejected = 0;
  uint32_t excessiveDurationRejected = 0;
  uint32_t pulseBufferOverflows = 0;
  uint32_t decoderAttempts = 0;
  uint32_t crcValid2GigPackets = 0;
  uint32_t duplicatePacketsSuppressed = 0;
  uint32_t learnedSlotMatches = 0;
  uint32_t mqttEventsPublished = 0;
  uint16_t lastCompletedPulseCount = 0;
  uint32_t lastCompletedDurationUs = 0;
  String lastDecodedDeviceId;
  String lastDecodedCode;
  uint8_t lastDecodedChannel = 0;
  uint8_t lastDecodedEvent = 0;
  uint8_t lastDecodedRepeats = 0;
  bool lastDecodedContactOpen = false;
  uint32_t lastDecodedAtMs = 0;
  uint32_t rawCandidates = 0;
  uint32_t acceptedFrames = 0;
  uint32_t rejectedFrames = 0;
  uint32_t backgroundFilteredFrames = 0;
  uint32_t txCount = 0;
  uint32_t txErrors = 0;
  uint32_t restoreFailures = 0;
  uint32_t restoreSuccesses = 0;
  uint32_t forcedRestores = 0;
  uint32_t temporaryOperationTimeouts = 0;
  uint32_t homeProfileUnavailableMs = 0;
  uint32_t lastLoopTimeUs = 0;
  uint32_t maxLoopTimeUs = 0;
  float lastNoiseFloorDbm = -127.0F;
  String lastRejectReason;
  uint8_t probePartnum = 0xFF;
  uint8_t probeVersion = 0xFF;
  uint8_t probeStatusByte = 0xFF;
  uint8_t probeSampleCount = 0;
  uint8_t probeReadySamples = 0;
  uint8_t probeValidSamples = 0;
  uint8_t probePartnumSamples[OPENRF_CC1101_PROBE_SAMPLES] = {};
  uint8_t probeVersionSamples[OPENRF_CC1101_PROBE_SAMPLES] = {};
  uint8_t probeStatusSamples[OPENRF_CC1101_PROBE_SAMPLES] = {};
  String probeDiagnosis;
  bool probePassed = false;
  uint8_t probeIocfg0 = 0xFF;
  uint8_t probePktctrl0 = 0xFF;
  uint8_t probeMdmcfg2 = 0xFF;
  bool receiveConfigVerified = false;
  String gdo0Function = "unknown";
  bool gdo0Inverted = false;
  String captureBackend = "gpio_isr";
  bool captureActive = false;
};

struct RadioStatus {
  RadioProfile activeProfile = RadioProfile::TwoGig345;
  float frequencyMHz = 345.0F;
  RadioMode mode = RadioMode::OFFLINE;
  bool initialized = false;
  bool twoGigMonitoring = true;
  bool temporaryMode = false;
  bool homeProfileVerified = false;
  bool restorePending = false;
  uint32_t temporaryModeRemainingMs = 0;
  uint32_t restoreAttempts = 0;
  uint32_t lastProfileSwitchMs = 0;
  String operationName;
  float operationFrequencyMHz = 0.0F;
  RadioOperationResult lastOperation;
  FanCommandResult lastFanResult;
};

class RadioManager {
 public:
  bool begin();
  void loop();
  bool startReceive();
  bool stopReceive();
  bool isInitialized() const;
  bool isReceiving() const;
  float getRSSI();
  float getFrequency() const;
  const char* getChipName() const;
  const char* getModeName() const;
  int16_t getLastError() const;

  RawFrameInfo getLastFrameInfo() const;
  uint16_t copyLastRaw(int16_t* destination, uint16_t capacity) const;
  bool hasRawFrame() const;

  bool startLearning();
  bool acceptLearnCapture();
  bool discardLearnCapture();
  bool testSendLearnCapture(uint8_t repeats);
  bool sendRaw(const int16_t* pulses, uint16_t pulseCount, uint8_t repeats);
  bool sendRawAtFrequency(const int16_t* pulses, uint16_t pulseCount,
                          uint8_t repeats, float frequencyMHz,
                          const char* operationName = "RF transmit");
  LearnCaptureInfo getLearnCaptureInfo() const;
  uint16_t copyLearnRaw(int16_t* destination, uint16_t capacity) const;
  const char* getLearnStateName() const;
  RadioDiagnostics getDiagnostics() const;
  void noteDecoderAttempt();
  void noteCrcValid2Gig(uint64_t code, uint8_t repeats);
  void noteDuplicatePacketsSuppressed(uint8_t count = 1);
  void noteLearnedSlotMatches(uint8_t count = 1);
  void noteMqttEventPublished();
  void resetPipelineDiagnostics();

  // ── Radio profiles ────────────────────────────────────────────────────
  const char* profileName(RadioProfile p) const;
  const RadioProfileConfig& profileConfig(RadioProfile p) const;
  bool applyRadioProfile(RadioProfile profile);
  bool returnToTwoGig();
  RadioProfile activeProfile() const;

  // ── Fan commands ──────────────────────────────────────────────────────
  bool sendFanCommand(const FanCommand& command);
  bool beginFanCapture(uint32_t durationMs);
  bool beginCaptureAtFrequency(float frequencyMHz, uint32_t durationMs,
                               const char* operationName = "RF capture");
  bool cancelTemporaryOperation();
  bool cancelFanCapture();
  bool isFanCaptureActive() const;
  bool isTemporaryOperationActive() const;
  uint32_t temporaryOperationRemainingMs() const;
  const char* temporaryOperationName() const;
  uint32_t fanCaptureRemainingMs() const;
  bool isFanCaptureReady() const;

  // ── Status ────────────────────────────────────────────────────────────
  RadioStatus getStatus() const;

 private:
  RadioProfileConfig activeConfig() const;
  bool applyProfileInternal(const RadioProfileConfig& cfg, RadioProfile profile);
  bool beginTemporaryProfile(float frequencyMHz, const char* operationName);
  bool transmitPulses(const int16_t* pulses, uint16_t pulseCount, uint8_t repeats);
  bool stopCurrentProfile();
  bool enterReceiveForProfile(const RadioProfileConfig& cfg, RadioProfile profile);
  bool enterTxForProfile(const RadioProfileConfig& cfg);
  bool recalibrateAndStartRx(const RadioProfileConfig& cfg);
  void finishOperation(bool sent, bool restored, uint32_t startedAtMs,
                       const char* successMessage, const char* failureMessage);
  void clearRxBuffers();
  void finalizeFrame();
  bool validateFrame(const int16_t* data, uint16_t count, uint32_t durationUs,
                     String& reason) const;
  bool validateLearnSignal(float frameRssi, String& reason) const;
  void waitUs(uint32_t durationUs);
  void recordLoopTime(uint32_t startedUs);
  void recordHomeProfileAvailability();

  bool initialized_ = false;
  RadioProfile activeProfile_ = RadioProfile::TwoGig345;
  RadioMode mode_ = RadioMode::OFFLINE;
  float lastRssi_ = -127.0F;
  float framePeakRssi_ = -127.0F;
  uint32_t lastRssiReadMs_ = 0;
  int16_t lastError_ = 0;
  RadioDiagnostics diagnostics_;

  bool radioLocked_ = false;
  bool temporaryCaptureActive_ = false;
  uint32_t temporaryOperationEndMs_ = 0;
  uint32_t temporaryModeStartedAt_ = 0;
  uint32_t lastRestoreAttemptMs_ = 0;
  uint32_t restoreAttempts_ = 0;
  bool restorePending_ = false;
  bool homeProfileVerified_ = false;
  bool homeProfileUnavailableActive_ = false;
  uint32_t homeProfileUnavailableStartedMs_ = 0;
  String temporaryOperationName_;
  float temporaryOperationFrequencyMHz_ = 0.0F;
  RadioProfileConfig customProfileConfig_{};
  RadioOperationResult lastOperation_;
  FanCommandResult lastFanResult_;
};

extern RadioManager Radio;
