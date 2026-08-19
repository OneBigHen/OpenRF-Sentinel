#include <Arduino.h>
#include <RadioLib.h>

#include "hardware.h"
#include "home_profile_guard.h"
#include "radio.h"
#include "analyzer.h"
#include "capture_policy.h"
#include "cc1101_probe.h"
#include "protocol_decoder.h"
#include "rf_policy.h"
#include "runtime_guard.h"
#include "two_gig_event.h"

namespace {
#ifdef ESP32
SPISettings cc1101SpiSettings(2000000, MSBFIRST, SPI_MODE0);
SPIClass openRfSpi(VSPI);
CC1101 cc1101 = new Module(OPENRF_CC1101_CS_PIN, OPENRF_CC1101_GDO0_PIN,
                           RADIOLIB_NC, OPENRF_CC1101_GDO2_PIN,
                           openRfSpi, cc1101SpiSettings);
#else
CC1101 cc1101 = new Module(OPENRF_CC1101_CS_PIN, OPENRF_CC1101_GDO0_PIN,
                           RADIOLIB_NC, OPENRF_CC1101_GDO2_PIN);
#endif

constexpr uint32_t RSSI_REFRESH_INTERVAL_MS = 20;
constexpr uint16_t MIN_CAPTURE_PULSES = 20;
constexpr uint16_t MIN_VALID_PULSES = 30;
constexpr uint16_t MIN_MONITOR_PULSES = 40;
constexpr uint16_t MAX_VALID_PULSES = 500;
constexpr uint32_t MIN_FRAME_DURATION_US = 10000;
constexpr uint32_t MIN_MONITOR_DURATION_US = 10000;
constexpr uint32_t MAX_FRAME_DURATION_US = 400000;
// 2GIG short pulses are approximately 136-150 us. Do not discard the lower
// end of that timing class or the ISR merges adjacent Manchester levels.
constexpr uint32_t NOISE_US = 80;
constexpr float LEARN_RSSI_DELTA_DB = 6.0F;
constexpr uint16_t MAX_CLUSTER_COUNT = 12;
constexpr uint32_t FAN_CAPTURE_MAX_MS = 60000;
constexpr uint32_t RESTORE_RETRY_INTERVAL_MS = 250;
constexpr uint32_t MAX_TRANSMIT_DURATION_US = 5000000;

int16_t lastRaw[OPENRF_MAX_RAW_PULSES];
int16_t candidateRaw[OPENRF_MAX_RAW_PULSES];

// ── Dual profile configurations ─────────────────────────────────────────
const RadioProfileConfig PROFILE_2GIG_345 = {
  .frequencyMHz        = OPENRF_2GIG_FREQUENCY_MHZ,
  .bitRateKbps         = OPENRF_2GIG_BIT_RATE_KBPS,
  .rxBandwidthKHz      = OPENRF_2GIG_RX_BANDWIDTH_KHZ,
  .frequencyDeviationKHz = OPENRF_2GIG_FREQUENCY_DEVIATION_KHZ,
  .ookEnabled          = true,
  .outputPowerDbm      = OPENRF_2GIG_OUTPUT_POWER_DBM,
  .preambleBits        = OPENRF_2GIG_PREAMBLE_BITS,
  .mode                = RadioMode::RX,
};

const RadioProfileConfig PROFILE_FAN_433 = {
  .frequencyMHz        = OPENRF_FAN_FREQUENCY_MHZ,
  .bitRateKbps         = OPENRF_FAN_BIT_RATE_KBPS,
  .rxBandwidthKHz      = OPENRF_FAN_RX_BANDWIDTH_KHZ,
  .frequencyDeviationKHz = OPENRF_FAN_FREQUENCY_DEVIATION_KHZ,
  .ookEnabled          = true,
  .outputPowerDbm      = OPENRF_FAN_OUTPUT_POWER_DBM,
  .preambleBits        = OPENRF_FAN_PREAMBLE_BITS,
  .mode                = RadioMode::RX,
};

RadioProfileConfig genericProfile(float frequencyMHz) {
  return {
    .frequencyMHz = frequencyMHz,
    .bitRateKbps = 4.8F,
    .rxBandwidthKHz = 325.0F,
    .frequencyDeviationKHz = 5.0F,
    .ookEnabled = true,
    .outputPowerDbm = 10,
    .preambleBits = 16,
    .mode = RadioMode::RX,
  };
}

volatile int16_t rxPulses[OPENRF_MAX_RAW_PULSES];
volatile uint16_t rxCount = 0;
volatile uint32_t lastEdgeUs = 0;
volatile int lastLevel = LOW;
volatile bool frameReady = false;
volatile bool captureEnabled = false;
volatile bool rxOverflowed = false;
volatile uint32_t gpioEdgesObserved = 0;
volatile uint32_t pulseBufferOverflows = 0;

RawFrameInfo lastFrame;
int16_t learnRaw[OPENRF_MAX_RAW_PULSES];
LearnCaptureInfo learnCapture;

void IRAM_ATTR appendTerminalDataRun() {
  if (rxCount < OPENRF_MAX_RAW_PULSES) {
    const int16_t terminalUs = static_cast<int16_t>(
        openRfTerminalRunUs(OPENRF_CAPTURE_QUIET_GAP_US + 1));
    rxPulses[rxCount++] = lastLevel == HIGH ? terminalUs : -terminalUs;
  } else if (!rxOverflowed) {
    rxOverflowed = true;
    ++pulseBufferOverflows;
  }
}

void IRAM_ATTR gdo0ISR() {
  if (!captureEnabled) return;
  ++gpioEdgesObserved;
  const uint32_t now = micros();
  const uint32_t duration = now - lastEdgeUs;
  lastEdgeUs = now;
  const int level = digitalRead(OPENRF_CC1101_GDO0_PIN);

  if (duration < NOISE_US) {
    lastLevel = level;
    return;
  }
  if (frameReady) {
    lastLevel = level;
    return;
  }
  if (openRfGapEndsBurst(duration)) {
    if (rxCount >= MIN_CAPTURE_PULSES) {
      appendTerminalDataRun();
      frameReady = true;
    }
    else rxCount = 0;
    lastLevel = level;
    return;
  }
  if (rxCount < OPENRF_MAX_RAW_PULSES) {
    const int32_t signedDuration = (lastLevel == HIGH)
        ? static_cast<int32_t>(duration)
        : -static_cast<int32_t>(duration);
    rxPulses[rxCount++] = static_cast<int16_t>(signedDuration);
  } else if (!rxOverflowed) {
    rxOverflowed = true;
    ++pulseBufferOverflows;
  }
  lastLevel = level;
}

#ifdef ESP32
struct RawRegisterRead {
  bool ready = false;
  uint8_t status = 0xFF;
  uint8_t value = 0xFF;
};

RawRegisterRead rawCc1101Read(uint8_t address, bool statusRegister) {
  RawRegisterRead result;
  openRfSpi.beginTransaction(cc1101SpiSettings);
  digitalWrite(OPENRF_CC1101_CS_PIN, LOW);

  const uint32_t startedUs = micros();
  while (digitalRead(OPENRF_CC1101_MISO_PIN) == HIGH &&
         static_cast<uint32_t>(micros() - startedUs) < 2000) {
    delayMicroseconds(1);
  }
  result.ready = digitalRead(OPENRF_CC1101_MISO_PIN) == LOW;
  if (result.ready) {
    result.status = openRfSpi.transfer(
        cc1101ReadCommand(address, statusRegister));
    result.value = openRfSpi.transfer(0x00);
  }

  digitalWrite(OPENRF_CC1101_CS_PIN, HIGH);
  openRfSpi.endTransaction();
  return result;
}

bool rawCc1101Probe(RadioDiagnostics& diag) {
  Serial.println("-- bounded CC1101 identity probe --");
  diag.probeSampleCount = OPENRF_CC1101_PROBE_SAMPLES;
  diag.probeReadySamples = 0;
  diag.probeValidSamples = 0;
  diag.probePassed = false;

  for (uint8_t sample = 0; sample < OPENRF_CC1101_PROBE_SAMPLES; ++sample) {
    const RawRegisterRead part = rawCc1101Read(0x30, true);
    const RawRegisterRead version = rawCc1101Read(0x31, true);
    const bool ready = part.ready && version.ready;
    diag.probePartnumSamples[sample] = ready ? part.value : 0xFF;
    diag.probeVersionSamples[sample] = ready ? version.value : 0xFF;
    diag.probeStatusSamples[sample] = ready ? version.status : 0xFF;
    if (ready) ++diag.probeReadySamples;
    if (ready && cc1101IdentityPlausible(part.value, version.value)) {
      ++diag.probeValidSamples;
    }

    Serial.print("CC1101 identity sample "); Serial.print(sample + 1);
    Serial.print(": status=0x"); Serial.print(diag.probeStatusSamples[sample], HEX);
    Serial.print(" PARTNUM=0x"); Serial.print(diag.probePartnumSamples[sample], HEX);
    Serial.print(" VERSION=0x"); Serial.println(diag.probeVersionSamples[sample], HEX);
    delay(2);
  }

  uint8_t verifiedPartnum = 0xFF;
  uint8_t verifiedVersion = 0xFF;
  diag.probePassed = cc1101IdentityStable(
      diag.probePartnumSamples, diag.probeVersionSamples,
      diag.probeSampleCount, 3, verifiedPartnum, verifiedVersion);
  diag.probePartnum = verifiedPartnum;
  diag.probeVersion = verifiedVersion;
  diag.probeStatusByte =
      diag.probeStatusSamples[OPENRF_CC1101_PROBE_SAMPLES - 1];

  if (diag.probePassed) {
    char message[64];
    snprintf(message, sizeof(message),
             "stable CC1101 identity PARTNUM=0x%02X VERSION=0x%02X",
             verifiedPartnum, verifiedVersion);
    diag.probeDiagnosis = message;
  } else {
    diag.probeDiagnosis =
        "CC1101 identity unstable or invalid after 5 bounded reads";
  }
  Serial.print("diagnosis: "); Serial.println(diag.probeDiagnosis);
  Serial.println("-- end probe --");
  return diag.probePassed;
}

bool verifyCc1101ReceiveConfig(RadioDiagnostics& diag) {
  const RawRegisterRead iocfg0 = rawCc1101Read(0x02, false);
  const RawRegisterRead pktctrl0 = rawCc1101Read(0x08, false);
  const RawRegisterRead mdmcfg2 = rawCc1101Read(0x12, false);
  if (!(iocfg0.ready && pktctrl0.ready && mdmcfg2.ready)) {
    diag.receiveConfigVerified = false;
    diag.gdo0Function = "spi_read_failed";
    return false;
  }

  diag.probeIocfg0 = iocfg0.value;
  diag.probePktctrl0 = pktctrl0.value;
  diag.probeMdmcfg2 = mdmcfg2.value;
  diag.gdo0Inverted = (iocfg0.value & 0x40) != 0;
  const bool asyncData = (iocfg0.value & 0x3F) == 0x0D;
  const bool asyncPacketMode = (pktctrl0.value & 0x30) == 0x30;
  const bool ook = (mdmcfg2.value & 0x70) == 0x30;
  diag.receiveConfigVerified = asyncData && asyncPacketMode && ook &&
                               !diag.gdo0Inverted;
  diag.gdo0Function = asyncData ? "raw_async_data" : "unexpected_mapping";
  return diag.receiveConfigVerified;
}
#endif
}  // namespace

RadioManager Radio;

// ── Profile helpers ────────────────────────────────────────────────────────

const char* RadioManager::profileName(RadioProfile p) const {
  switch (p) {
    case RadioProfile::TwoGig345: return "2gig_345";
    case RadioProfile::Fan433: return "fan_433";
    case RadioProfile::Generic: return "generic_rf";
    default: return "unknown";
  }
}

const RadioProfileConfig& RadioManager::profileConfig(RadioProfile p) const {
  switch (p) {
    case RadioProfile::Fan433: return PROFILE_FAN_433;
    case RadioProfile::Generic: return customProfileConfig_;
    default: return PROFILE_2GIG_345;
  }
}

RadioProfileConfig RadioManager::activeConfig() const {
  return profileConfig(activeProfile_);
}

RadioProfile RadioManager::activeProfile() const {
  return activeProfile_;
}

RadioStatus RadioManager::getStatus() const {
  RadioStatus s;
  s.activeProfile = activeProfile_;
  s.frequencyMHz = activeConfig().frequencyMHz;
  s.mode = mode_;
  s.initialized = initialized_;
  s.homeProfileVerified = homeProfileVerified_;
  s.restorePending = restorePending_;
  s.twoGigMonitoring = homeProfileAvailable(homeProfileVerified_, radioLocked_, restorePending_) &&
                        activeProfile_ == RadioProfile::TwoGig345 && mode_ == RadioMode::RX;
  s.temporaryMode = radioLocked_ || temporaryCaptureActive_;
  s.restoreAttempts = restoreAttempts_;
  s.lastProfileSwitchMs = temporaryModeStartedAt_;
  s.operationFrequencyMHz = temporaryOperationFrequencyMHz_;
  if (restorePending_) {
    s.operationName = "restoring_home_profile";
  } else if (radioLocked_) {
    s.operationName = temporaryOperationName_;
  }
  s.lastOperation = lastOperation_;
  s.lastFanResult = lastFanResult_;

  if (temporaryCaptureActive_) {
    const int32_t remaining = static_cast<int32_t>(temporaryOperationEndMs_) -
                              static_cast<int32_t>(millis());
    s.temporaryModeRemainingMs = remaining > 0 ? static_cast<uint32_t>(remaining) : 0;
  } else if (radioLocked_) {
    s.temporaryModeRemainingMs = 0;
  }
  return s;
}

// ── Initialization ─────────────────────────────────────────────────────────

bool RadioManager::begin() {
  initialized_ = false;
  mode_ = RadioMode::OFFLINE;
  activeProfile_ = RadioProfile::TwoGig345;
  radioLocked_ = false;
  temporaryCaptureActive_ = false;
  temporaryOperationEndMs_ = 0;
  temporaryOperationName_ = "";
  temporaryOperationFrequencyMHz_ = 0.0F;
  restorePending_ = false;
  restoreAttempts_ = 0;
  lastRestoreAttemptMs_ = 0;
  homeProfileVerified_ = false;
  homeProfileUnavailableActive_ = false;
  homeProfileUnavailableStartedMs_ = 0;
  customProfileConfig_ = genericProfile(433.92F);
  lastOperation_ = RadioOperationResult{};
  lastRssi_ = -127.0F;
  framePeakRssi_ = -127.0F;
  lastFrame = RawFrameInfo{};
  learnCapture = LearnCaptureInfo{};
  diagnostics_ = RadioDiagnostics{};
  noInterrupts();
  gpioEdgesObserved = 0;
  pulseBufferOverflows = 0;
  rxOverflowed = false;
  interrupts();
  lastFanResult_ = FanCommandResult{};
  analyzerReset();

  Serial.println("CC1101 init started (default: 2GIG 345 MHz)");

#ifdef ESP32
  Serial.print("SPI: VSPI  SCK="); Serial.print(OPENRF_CC1101_SCK_PIN);
  Serial.print(" MISO="); Serial.print(OPENRF_CC1101_MISO_PIN);
  Serial.print(" MOSI="); Serial.print(OPENRF_CC1101_MOSI_PIN);
  Serial.print(" CS="); Serial.print(OPENRF_CC1101_CS_PIN);
  Serial.print(" GDO0="); Serial.print(OPENRF_CC1101_GDO0_PIN);
  Serial.print(" GDO2="); Serial.println(OPENRF_CC1101_GDO2_PIN);

  pinMode(OPENRF_CC1101_CS_PIN, OUTPUT);
  digitalWrite(OPENRF_CC1101_CS_PIN, HIGH);
  delay(1);
  openRfSpi.begin(OPENRF_CC1101_SCK_PIN, OPENRF_CC1101_MISO_PIN, OPENRF_CC1101_MOSI_PIN, -1);
#endif

  const auto& cfg = PROFILE_2GIG_345;

  lastError_ = cc1101.begin(cfg.frequencyMHz, cfg.bitRateKbps,
      cfg.frequencyDeviationKHz, cfg.rxBandwidthKHz,
      static_cast<int8_t>(cfg.outputPowerDbm), cfg.preambleBits);
  if (lastError_ != RADIOLIB_ERR_NONE) {
    mode_ = RadioMode::ERROR;
    Serial.print("CC1101 begin failed, code: ");
    Serial.println(lastError_);
    return false;
  }
#ifdef ESP32
  if (!rawCc1101Probe(diagnostics_)) {
    mode_ = RadioMode::ERROR;
    Serial.println("CC1101 identity verification failed; receiver will not start");
    return false;
  }
#endif
  lastError_ = cc1101.setOOK(cfg.ookEnabled);
  if (lastError_ != RADIOLIB_ERR_NONE) {
    mode_ = RadioMode::ERROR;
    Serial.print("OOK failed, code: ");
    Serial.println(lastError_);
    return false;
  }
  lastError_ = cc1101.disableSyncWordFiltering();
  if (lastError_ != RADIOLIB_ERR_NONE) {
    mode_ = RadioMode::ERROR;
    Serial.print("sync filter failed, code: ");
    Serial.println(lastError_);
    return false;
  }
  lastError_ = cc1101.setPreambleLength(cfg.preambleBits);
  if (lastError_ != RADIOLIB_ERR_NONE) {
    mode_ = RadioMode::ERROR;
    Serial.print("preamble failed, code: ");
    Serial.println(lastError_);
    return false;
  }

  initialized_ = true;
  mode_ = RadioMode::IDLE;
  if (!startReceive()) {
    initialized_ = false;
    homeProfileVerified_ = false;
    Serial.println("RAW RX start failed");
    return false;
  }
  homeProfileVerified_ = true;
  Serial.println("CC1101 ready on 2GIG 345 MHz");
  return true;
}

// ── Profile switching ──────────────────────────────────────────────────────

void RadioManager::clearRxBuffers() {
  noInterrupts();
  rxCount = 0;
  frameReady = false;
  captureEnabled = false;
  lastEdgeUs = micros();
  interrupts();
}

bool RadioManager::stopCurrentProfile() {
  if (!initialized_) return false;
  detachInterrupt(digitalPinToInterrupt(OPENRF_CC1101_GDO0_PIN));
  diagnostics_.captureActive = false;
  noInterrupts();
  captureEnabled = false;
  rxCount = 0;
  frameReady = false;
  interrupts();

  lastError_ = cc1101.standby();
  if (lastError_ != RADIOLIB_ERR_NONE) {
    Serial.print("standby failed, code: ");
    Serial.println(lastError_);
    mode_ = RadioMode::ERROR;
    return false;
  }
  mode_ = RadioMode::IDLE;
  return true;
}

bool RadioManager::recalibrateAndStartRx(const RadioProfileConfig& cfg) {
  // RadioLib CC1101 does SCAL after frequency change when calling
  // startReceive() or receiveDirectAsync(). For direct async mode,
  // the module recalibrates the PLL when entering RX state.
  // We call a brief standby/setFrequency sequence to ensure the
  // new frequency has a clean SCAL result.
  lastError_ = cc1101.standby();
  if (lastError_ != RADIOLIB_ERR_NONE) return false;

  // Trigger explicit frequency calibration by calling setFrequency
  // which performs the SCAL strobe internally.
  lastError_ = cc1101.setFrequency(cfg.frequencyMHz);
  if (lastError_ != RADIOLIB_ERR_NONE) {
    Serial.print("setFrequency failed, code: ");
    Serial.println(lastError_);
    return false;
  }

  return true;
}

bool RadioManager::enterReceiveForProfile(const RadioProfileConfig& cfg, RadioProfile profile) {
  if (!recalibrateAndStartRx(cfg)) return false;

  clearRxBuffers();

  lastError_ = cc1101.receiveDirectAsync();
  if (lastError_ != RADIOLIB_ERR_NONE) {
    mode_ = RadioMode::ERROR;
    Serial.print("receiveDirectAsync failed, code: ");
    Serial.println(lastError_);
    return false;
  }
#ifdef ESP32
  if (!verifyCc1101ReceiveConfig(diagnostics_)) {
    mode_ = RadioMode::ERROR;
    Serial.println("CC1101 GDO0 async OOK configuration verification failed");
    return false;
  }
#endif

  pinMode(OPENRF_CC1101_GDO0_PIN, INPUT);
  lastLevel = digitalRead(OPENRF_CC1101_GDO0_PIN);
  lastEdgeUs = micros();
  framePeakRssi_ = -127.0F;

  noInterrupts();
  captureEnabled = true;
  interrupts();
  attachInterrupt(digitalPinToInterrupt(OPENRF_CC1101_GDO0_PIN), gdo0ISR, CHANGE);
  diagnostics_.captureBackend = "gpio_isr";
  diagnostics_.captureActive = true;
  mode_ = RadioMode::RX;
  if (activeProfile_ == RadioProfile::TwoGig345 && !radioLocked_) {
    homeProfileVerified_ = true;
  }
  return true;
}

bool RadioManager::enterTxForProfile(const RadioProfileConfig& cfg) {
  if (!recalibrateAndStartRx(cfg)) return false;

  // Direct TX drives GDO0 as an output. Detach the receive ISR before doing
  // that so a level change from our own waveform cannot be mistaken for an RX
  // edge or mutate the capture buffers while the command is being sent.
  detachInterrupt(digitalPinToInterrupt(OPENRF_CC1101_GDO0_PIN));
  diagnostics_.captureActive = false;
  noInterrupts();
  captureEnabled = false;
  frameReady = false;
  rxCount = 0;
  interrupts();

  lastError_ = cc1101.transmitDirectAsync();
  if (lastError_ != RADIOLIB_ERR_NONE) {
    diagnostics_.txErrors++;
    Serial.print("TX start failed, code: ");
    Serial.println(lastError_);
    return false;
  }

  pinMode(OPENRF_CC1101_GDO0_PIN, OUTPUT);
  digitalWrite(OPENRF_CC1101_GDO0_PIN, LOW);
  mode_ = RadioMode::TX;
  return true;
}

bool RadioManager::applyProfileInternal(const RadioProfileConfig& cfg, RadioProfile profile) {
  if (!initialized_) return false;

  Serial.print("[RADIO] Switching ");
  Serial.print(profileConfig(activeProfile_).frequencyMHz, 3);
  Serial.print(" -> ");
  Serial.print(cfg.frequencyMHz, 3);
  Serial.println(" MHz");

  if (!stopCurrentProfile()) return false;

  lastError_ = cc1101.setFrequency(cfg.frequencyMHz);
  if (lastError_ != RADIOLIB_ERR_NONE) {
    Serial.print("setFrequency failed, code: ");
    Serial.println(lastError_);
    mode_ = RadioMode::ERROR;
    return false;
  }

  lastError_ = cc1101.setBitRate(cfg.bitRateKbps);
  if (lastError_ != RADIOLIB_ERR_NONE) {
    Serial.print("setBitRate failed, code: ");
    Serial.println(lastError_);
    return false;
  }

  lastError_ = cc1101.setRxBandwidth(cfg.rxBandwidthKHz);
  if (lastError_ != RADIOLIB_ERR_NONE) {
    Serial.print("setRxBandwidth failed, code: ");
    Serial.println(lastError_);
    return false;
  }

  lastError_ = cc1101.setFrequencyDeviation(cfg.frequencyDeviationKHz);
  if (lastError_ != RADIOLIB_ERR_NONE) {
    Serial.print("setFrequencyDeviation failed, code: ");
    Serial.println(lastError_);
    return false;
  }

  lastError_ = cc1101.setOOK(cfg.ookEnabled);
  if (lastError_ != RADIOLIB_ERR_NONE) {
    Serial.print("setOOK failed, code: ");
    Serial.println(lastError_);
    return false;
  }

  lastError_ = cc1101.disableSyncWordFiltering();
  if (lastError_ != RADIOLIB_ERR_NONE) {
    Serial.print("sync filter failed, code: ");
    Serial.println(lastError_);
    return false;
  }

  lastError_ = cc1101.setPreambleLength(cfg.preambleBits);
  if (lastError_ != RADIOLIB_ERR_NONE) return false;

  activeProfile_ = profile;

  if (!enterReceiveForProfile(cfg, profile)) {
    mode_ = RadioMode::ERROR;
    return false;
  }

  Serial.print("[RADIO] ");
  Serial.print(profileName(profile));
  Serial.println(" profile applied and calibrated, receiver active");
  return true;
}

bool RadioManager::applyRadioProfile(RadioProfile profile) {
  if (profile == RadioProfile::TwoGig345) return returnToTwoGig();
  if (profile == RadioProfile::Generic) {
    return beginTemporaryProfile(customProfileConfig_.frequencyMHz, "Generic RF operation");
  }
  return beginTemporaryProfile(profileConfig(profile).frequencyMHz, profileName(profile));
}

bool RadioManager::beginTemporaryProfile(float frequencyMHz, const char* operationName) {
  if (!initialized_) return false;
  if (!rfFrequencySupported(frequencyMHz)) {
    lastOperation_ = RadioOperationResult{};
    lastOperation_.name = operationName ? operationName : "RF operation";
    lastOperation_.frequencyMHz = frequencyMHz;
    lastOperation_.message = "Frequency is outside the CC1101 supported bands";
    return false;
  }
  if (radioLocked_ || restorePending_) {
    Serial.println("[RADIO] Temporary operation denied - radio is busy");
    lastOperation_ = RadioOperationResult{};
    lastOperation_.name = operationName ? operationName : "RF operation";
    lastOperation_.frequencyMHz = frequencyMHz;
    lastOperation_.message = "Radio is busy with another RF operation";
    return false;
  }
  if (learnCapture.state == LearnState::WAITING_FOR_SIGNAL) {
    lastOperation_ = RadioOperationResult{};
    lastOperation_.name = operationName ? operationName : "RF operation";
    lastOperation_.frequencyMHz = frequencyMHz;
    lastOperation_.message = "Another RF learn operation is already active";
    return false;
  }

  const RfFrequencyKind kind = rfFrequencyKind(frequencyMHz);
  RadioProfile profile = RadioProfile::Generic;
  if (kind == RfFrequencyKind::Fan433) profile = RadioProfile::Fan433;
  else if (kind == RfFrequencyKind::Home345) profile = RadioProfile::TwoGig345;
  else customProfileConfig_ = genericProfile(frequencyMHz);

  radioLocked_ = true;
  restorePending_ = false;
  homeProfileVerified_ = false;
  temporaryModeStartedAt_ = millis();
  temporaryOperationName_ = operationName ? operationName : "RF operation";
  temporaryOperationFrequencyMHz_ = frequencyMHz;
  lastOperation_ = RadioOperationResult{};
  lastOperation_.name = temporaryOperationName_;
  lastOperation_.frequencyMHz = frequencyMHz;

  Serial.println("[RADIO] Pausing current receiver");
  if (applyProfileInternal(profileConfig(profile), profile)) return true;

  lastOperation_.message = "Failed to apply the temporary RF profile";
  returnToTwoGig();
  return false;
}

bool RadioManager::returnToTwoGig() {
  const float previousFrequencyMHz = activeConfig().frequencyMHz;
  temporaryCaptureActive_ = false;
  temporaryOperationEndMs_ = 0;
  restorePending_ = true;
  radioLocked_ = true;
  homeProfileVerified_ = false;
  lastRestoreAttemptMs_ = millis();

  if (initialized_ && activeProfile_ == RadioProfile::TwoGig345 && mode_ == RadioMode::RX) {
    restorePending_ = false;
    radioLocked_ = false;
    homeProfileVerified_ = true;
    temporaryOperationName_ = "";
    temporaryOperationFrequencyMHz_ = 0.0F;
    if (lastOperation_.completedAtMs > 0 && !lastOperation_.restored) {
      lastOperation_.restored = true;
      lastOperation_.success = lastOperation_.workSucceeded;
      lastOperation_.homeUnavailableMs = millis() - temporaryModeStartedAt_;
      lastOperation_.completedAtMs = millis();
      lastOperation_.message = lastOperation_.workSucceeded
          ? "RF operation complete; home profile restored after retry"
          : "RF operation failed; home profile restored after retry";
    }
    diagnostics_.restoreSuccesses++;
    return true;
  }

  Serial.println("[RADIO] Restoring 2GIG profile");

  const auto& cfg = PROFILE_2GIG_345;
  restoreAttempts_++;

  if (!initialized_ || !stopCurrentProfile()) {
    diagnostics_.restoreFailures++;
    mode_ = RadioMode::ERROR;
    return false;
  }

  lastError_ = cc1101.setFrequency(cfg.frequencyMHz);
  if (lastError_ != RADIOLIB_ERR_NONE) goto restore_failed;
  lastError_ = cc1101.setBitRate(cfg.bitRateKbps);
  if (lastError_ != RADIOLIB_ERR_NONE) goto restore_failed;
  lastError_ = cc1101.setRxBandwidth(cfg.rxBandwidthKHz);
  if (lastError_ != RADIOLIB_ERR_NONE) goto restore_failed;
  lastError_ = cc1101.setFrequencyDeviation(cfg.frequencyDeviationKHz);
  if (lastError_ != RADIOLIB_ERR_NONE) goto restore_failed;
  lastError_ = cc1101.setOOK(cfg.ookEnabled);
  if (lastError_ != RADIOLIB_ERR_NONE) goto restore_failed;
  lastError_ = cc1101.disableSyncWordFiltering();
  if (lastError_ != RADIOLIB_ERR_NONE) goto restore_failed;
  lastError_ = cc1101.setPreambleLength(cfg.preambleBits);
  if (lastError_ != RADIOLIB_ERR_NONE) goto restore_failed;

  activeProfile_ = RadioProfile::TwoGig345;

  if (!enterReceiveForProfile(cfg, RadioProfile::TwoGig345)) {
    mode_ = RadioMode::ERROR;
    return false;
  }

  Serial.print("[RADIO] Switching ");
  Serial.print(previousFrequencyMHz, 3);
  Serial.print(" -> ");
  Serial.print(cfg.frequencyMHz, 3);
  Serial.println(" MHz");
  Serial.println("[RADIO] 2GIG receiver active");

  restorePending_ = false;
  radioLocked_ = false;
  homeProfileVerified_ = true;
  temporaryOperationName_ = "";
  temporaryOperationFrequencyMHz_ = 0.0F;
  if (lastOperation_.completedAtMs > 0 && !lastOperation_.restored) {
    lastOperation_.restored = true;
    lastOperation_.success = lastOperation_.workSucceeded;
    lastOperation_.homeUnavailableMs = millis() - temporaryModeStartedAt_;
    lastOperation_.completedAtMs = millis();
    lastOperation_.message = lastOperation_.workSucceeded
        ? "RF operation complete; home profile restored"
        : "RF operation failed; home profile restored";
  }
  diagnostics_.restoreSuccesses++;
  return true;

restore_failed:
  Serial.print("[RADIO] 2GIG profile setting failed, code: ");
  Serial.println(lastError_);
  diagnostics_.restoreFailures++;
  mode_ = RadioMode::ERROR;
  return false;
}

// ── Bounded transmit and capture operations ─────────────────────────────────

bool RadioManager::transmitPulses(const int16_t* pulses, uint16_t pulseCount,
                                  uint8_t repeats) {
  if (!pulses || pulseCount == 0 || pulseCount > OPENRF_MAX_RAW_PULSES) return false;
  const uint8_t cappedRepeats = constrain(repeats ? repeats : 1, 1, 10);
  uint64_t waveformDurationUs = 0;
  for (uint16_t i = 0; i < pulseCount; ++i) {
    waveformDurationUs += static_cast<uint32_t>(abs(static_cast<int32_t>(pulses[i])));
    if (waveformDurationUs > MAX_TRANSMIT_DURATION_US) {
      Serial.println("[RADIO] RF waveform exceeds the bounded transmit duration");
      return false;
    }
  }
  const uint64_t totalDurationUs = waveformDurationUs * cappedRepeats +
      15000ULL * (cappedRepeats - 1);
  if (totalDurationUs > MAX_TRANSMIT_DURATION_US) {
    Serial.println("[RADIO] RF replay exceeds the bounded transmit duration");
    return false;
  }
  if (!enterTxForProfile(activeConfig())) return false;

  pinMode(OPENRF_CC1101_GDO0_PIN, OUTPUT);
  digitalWrite(OPENRF_CC1101_GDO0_PIN, LOW);
  delay(10);

  for (uint8_t rep = 0; rep < cappedRepeats; ++rep) {
    for (uint16_t i = 0; i < pulseCount; ++i) {
      const int16_t pulse = pulses[i];
      digitalWrite(OPENRF_CC1101_GDO0_PIN, pulse > 0 ? HIGH : LOW);
      waitUs(static_cast<uint32_t>(abs(static_cast<int32_t>(pulse))));
      if ((i & 0x3F) == 0) runtimeGuardFeed();
    }
    digitalWrite(OPENRF_CC1101_GDO0_PIN, LOW);
    runtimeGuardFeed();
    if (rep + 1 < cappedRepeats) waitUs(15000);
  }

  digitalWrite(OPENRF_CC1101_GDO0_PIN, LOW);
  diagnostics_.txCount++;
  return true;
}

void RadioManager::finishOperation(bool sent, bool restored, uint32_t startedAtMs,
                                   const char* successMessage,
                                   const char* failureMessage) {
  lastOperation_.workSucceeded = sent;
  lastOperation_.success = sent && restored;
  lastOperation_.restored = restored;
  lastOperation_.homeUnavailableMs = millis() - startedAtMs;
  lastOperation_.completedAtMs = millis();
  if (sent && restored) lastOperation_.message = successMessage;
  else if (!restored) lastOperation_.message = "RF work finished, but home profile restore is pending";
  else lastOperation_.message = failureMessage;
}

bool RadioManager::sendRawAtFrequency(const int16_t* pulses, uint16_t pulseCount,
                                      uint8_t repeats, float frequencyMHz,
                                      const char* operationName) {
  if (!initialized_ || !pulses || pulseCount == 0 ||
      pulseCount > OPENRF_MAX_RAW_PULSES) {
    lastOperation_ = RadioOperationResult{};
    lastOperation_.name = operationName ? operationName : "RF transmit";
    lastOperation_.frequencyMHz = frequencyMHz;
    lastOperation_.message = "Invalid RF transmit request";
    return false;
  }
  if (!rfFrequencySupported(frequencyMHz)) {
    lastOperation_ = RadioOperationResult{};
    lastOperation_.name = operationName ? operationName : "RF transmit";
    lastOperation_.frequencyMHz = frequencyMHz;
    lastOperation_.message = "Frequency is outside the CC1101 supported bands";
    return false;
  }
  if (!beginTemporaryProfile(frequencyMHz, operationName)) return false;

  const uint32_t startedAtMs = temporaryModeStartedAt_;
  const bool sent = transmitPulses(pulses, pulseCount, repeats);
  lastError_ = cc1101.standby();
  if (lastError_ != RADIOLIB_ERR_NONE) diagnostics_.txErrors++;
  mode_ = RadioMode::IDLE;
  const bool restored = returnToTwoGig();
  finishOperation(sent && lastError_ == RADIOLIB_ERR_NONE, restored, startedAtMs,
                  "RF command sent and home profile restored", "RF transmission failed");
  return lastOperation_.success;
}

bool RadioManager::sendFanCommand(const FanCommand& command) {
  lastFanResult_ = FanCommandResult{};
  if (!command.valid || command.pulseCount == 0 ||
      (!command.pulses && !learnCapture.available)) {
    lastFanResult_.message = "Invalid fan command (no pulse data)";
    return false;
  }
  if (radioLocked_ || restorePending_) {
    lastFanResult_.message = "Radio is busy (another operation in progress)";
    return false;
  }

  const int16_t* pulses = command.pulses ? command.pulses : learnRaw;
  const bool sent = sendRawAtFrequency(
      pulses, command.pulseCount, command.repeats, OPENRF_FAN_FREQUENCY_MHZ,
      "Fan command");
  lastFanResult_.success = sent;
  lastFanResult_.message = lastOperation_.message;
  lastFanResult_.twoGigUnavailableMs = lastOperation_.homeUnavailableMs;
  Serial.print("[FAN] Slot ");
  Serial.print(command.slot);
  Serial.println(sent ? " sent, 2GIG restored" : " failed");
  return sent;
}

bool RadioManager::beginCaptureAtFrequency(float frequencyMHz, uint32_t durationMs,
                                           const char* operationName) {
  if (durationMs == 0) durationMs = 1000;
  const uint32_t cappedDuration = durationMs > FAN_CAPTURE_MAX_MS
      ? FAN_CAPTURE_MAX_MS : durationMs;
  if (!beginTemporaryProfile(frequencyMHz, operationName)) return false;

  if (!startLearning()) {
    returnToTwoGig();
    return false;
  }
  // startLearning() intentionally rejects an already-active capture. Mark
  // the temporary window active only after the learning state has been
  // entered, otherwise every generic/fan capture would self-reject.
  temporaryCaptureActive_ = true;
  temporaryOperationEndMs_ = millis() + cappedDuration;
  Serial.print("[RF] Capture window open for ");
  Serial.print(cappedDuration);
  Serial.print(" ms at ");
  Serial.print(frequencyMHz, 3);
  Serial.println(" MHz");
  return true;
}

bool RadioManager::beginFanCapture(uint32_t durationMs) {
  return beginCaptureAtFrequency(OPENRF_FAN_FREQUENCY_MHZ, durationMs,
                                 "Fan capture");
}

bool RadioManager::cancelTemporaryOperation() {
  if (!radioLocked_ || !temporaryCaptureActive_) return false;
  Serial.println("[RF] Temporary capture cancelled by user");
  discardLearnCapture();
  return returnToTwoGig();
}

bool RadioManager::cancelFanCapture() {
  if (!isFanCaptureActive()) return false;
  return cancelTemporaryOperation();
}

bool RadioManager::isTemporaryOperationActive() const {
  return radioLocked_ || restorePending_;
}

bool RadioManager::isFanCaptureActive() const {
  return temporaryCaptureActive_ &&
         rfFrequencyNear(temporaryOperationFrequencyMHz_, OPENRF_FAN_FREQUENCY_MHZ);
}

const char* RadioManager::temporaryOperationName() const {
  return temporaryOperationName_.c_str();
}

uint32_t RadioManager::temporaryOperationRemainingMs() const {
  if (!temporaryCaptureActive_) return 0;
  const int32_t remaining = static_cast<int32_t>(temporaryOperationEndMs_) -
                            static_cast<int32_t>(millis());
  return remaining > 0 ? static_cast<uint32_t>(remaining) : 0;
}

uint32_t RadioManager::fanCaptureRemainingMs() const {
  return isFanCaptureActive() ? temporaryOperationRemainingMs() : 0;
}

bool RadioManager::isFanCaptureReady() const {
  if (!isFanCaptureActive() || !lastFrame.available) return false;
  return millis() - temporaryModeStartedAt_ > 1000;
}

// ── Loop ───────────────────────────────────────────────────────────────────

void RadioManager::loop() {
  const uint32_t loopStartedUs = micros();
  recordHomeProfileAvailability();
  if (!initialized_) {
    recordLoopTime(loopStartedUs);
    return;
  }

  if (restorePending_ &&
      millis() - lastRestoreAttemptMs_ >= RESTORE_RETRY_INTERVAL_MS) {
    Serial.println("[RADIO] Restore pending; retrying home profile");
    returnToTwoGig();
  }

  // ── Watchdog: force 2GIG restore if stuck in temporary mode too long ──
  if (radioLocked_ && activeProfile_ != RadioProfile::TwoGig345 &&
      homeProfileLeaseExpired(temporaryModeStartedAt_, millis())) {
    Serial.println("[RADIO] Watchdog: forced return to 2GIG");
    diagnostics_.forcedRestores++;
    returnToTwoGig();
  }

  // ── Temporary capture timeout ──
  if (temporaryCaptureActive_ &&
      static_cast<int32_t>(millis() - temporaryOperationEndMs_) >= 0) {
    Serial.println("[RF] Capture window expired, restoring 2GIG");
    diagnostics_.temporaryOperationTimeouts++;
    const bool discardWaitingLearn = learnCapture.state == LearnState::WAITING_FOR_SIGNAL;
    returnToTwoGig();
    if (discardWaitingLearn) discardLearnCapture();
  }

  if (mode_ != RadioMode::RX) {
    recordHomeProfileAvailability();
    recordLoopTime(loopStartedUs);
    return;
  }

  const uint32_t nowMs = millis();
  if (nowMs - lastRssiReadMs_ >= RSSI_REFRESH_INTERVAL_MS) {
    lastRssiReadMs_ = nowMs;
    lastRssi_ = cc1101.getRSSI();
    uint16_t activeCount;
    noInterrupts(); activeCount = rxCount; interrupts();
    if (activeCount > 0 && lastRssi_ > framePeakRssi_) framePeakRssi_ = lastRssi_;
  }

  bool readyCopy;
  uint16_t countCopy;
  uint32_t edgeCopy;
  noInterrupts();
  readyCopy = frameReady; countCopy = rxCount; edgeCopy = lastEdgeUs;
  interrupts();

  if (!readyCopy && countCopy >= MIN_CAPTURE_PULSES &&
      openRfGapEndsBurst(static_cast<uint32_t>(micros() - edgeCopy))) {
    noInterrupts();
    if (!frameReady) appendTerminalDataRun();
    frameReady = true;
    interrupts();
    readyCopy = true;
  }
  if (readyCopy) finalizeFrame();
  recordHomeProfileAvailability();
  recordLoopTime(loopStartedUs);
}

// ── Validation ─────────────────────────────────────────────────────────────

bool RadioManager::validateFrame(const int16_t* data, uint16_t count,
                                 uint32_t durationUs, String& reason) const {
  if (count < MIN_VALID_PULSES) { reason = "too_few_pulses"; return false; }
  if (count > MAX_VALID_PULSES) { reason = "too_many_pulses"; return false; }
  if (durationUs < MIN_FRAME_DURATION_US) { reason = "frame_too_short"; return false; }
  if (durationUs > MAX_FRAME_DURATION_US) { reason = "frame_too_long"; return false; }

  uint16_t useful = 0;
  uint16_t alternating = 0;
  uint32_t centers[MAX_CLUSTER_COUNT] = {0};
  uint16_t hits[MAX_CLUSTER_COUNT] = {0};
  uint8_t clusters = 0;

  for (uint16_t i = 0; i < count; i++) {
    const uint32_t value = static_cast<uint32_t>(abs(static_cast<int32_t>(data[i])));
    if (i > 0 && ((data[i] > 0) != (data[i - 1] > 0))) alternating++;
    if (value >= NOISE_US && value <= 20000) useful++;
    bool assigned = false;
    for (uint8_t c = 0; c < clusters; c++) {
      const uint32_t tolerance = max(static_cast<uint32_t>(120), centers[c] / 4);
      const uint32_t diff = value > centers[c] ? value - centers[c] : centers[c] - value;
      if (diff <= tolerance) {
        centers[c] = (centers[c] * hits[c] + value) / (hits[c] + 1);
        hits[c]++;
        assigned = true;
        break;
      }
    }
    if (!assigned && clusters < MAX_CLUSTER_COUNT) {
      centers[clusters] = value;
      hits[clusters] = 1;
      clusters++;
    }
  }

  if (useful * 100UL < count * 80UL) { reason = "implausible_pulse_widths"; return false; }
  if (count > 1 && alternating * 100UL < (count - 1) * 88UL) {
    reason = "non_alternating_noise"; return false;
  }

  uint16_t rankedHits[MAX_CLUSTER_COUNT] = {0};
  for (uint8_t c = 0; c < clusters; c++) rankedHits[c] = hits[c];
  uint16_t topCoverage = 0;
  for (uint8_t pick = 0; pick < 6; pick++) {
    uint16_t best = 0; uint8_t bestIndex = 0xFF;
    for (uint8_t c = 0; c < clusters; c++) {
      if (rankedHits[c] > best) { best = rankedHits[c]; bestIndex = c; }
    }
    if (bestIndex == 0xFF) break;
    topCoverage += best;
    rankedHits[bestIndex] = 0;
  }
  if (topCoverage * 100UL < count * 78UL) { reason = "random_timing_pattern"; return false; }

  uint32_t dominant[2] = {0, 0};
  uint16_t dominantHits[2] = {0, 0};
  for (uint8_t c = 0; c < clusters; c++) {
    if (hits[c] > dominantHits[0]) {
      dominantHits[1] = dominantHits[0]; dominant[1] = dominant[0];
      dominantHits[0] = hits[c]; dominant[0] = centers[c];
    } else if (hits[c] > dominantHits[1]) {
      dominantHits[1] = hits[c]; dominant[1] = centers[c];
    }
  }
  if (!dominantHits[1]) { reason = "single_timing_class"; return false; }
  if (dominant[0] > dominant[1]) { const uint32_t t=dominant[0]; dominant[0]=dominant[1]; dominant[1]=t; }
  const float timingRatio = dominant[0] ? static_cast<float>(dominant[1]) / dominant[0] : 0.0F;
  if (dominant[0] < 80 || dominant[0] > 1800 || timingRatio < 1.35F || timingRatio > 6.5F) {
    reason = "implausible_timing_classes"; return false;
  }
  reason = "accepted";
  return true;
}

bool RadioManager::validateLearnSignal(float frameRssi, String& reason) const {
  if (learnCapture.noiseFloorDbm <= -120.0F) return true;
  if (frameRssi < learnCapture.noiseFloorDbm + LEARN_RSSI_DELTA_DB) {
    reason = "rssi_not_above_noise_floor";
    return false;
  }
  return true;
}

// ── Frame finalization ─────────────────────────────────────────────────────

void RadioManager::finalizeFrame() {
  uint16_t count = 0;
  noInterrupts();
  count = rxCount;
  if (count > OPENRF_MAX_RAW_PULSES) count = OPENRF_MAX_RAW_PULSES;
  for (uint16_t i = 0; i < count; i++) candidateRaw[i] = rxPulses[i];
  rxCount = 0; frameReady = false; rxOverflowed = false; lastEdgeUs = micros();
  lastLevel = digitalRead(OPENRF_CC1101_GDO0_PIN);
  interrupts();

  uint32_t totalDuration = 0;
  for (uint16_t i = 0; i < count; i++)
    totalDuration += static_cast<uint32_t>(abs(static_cast<int32_t>(candidateRaw[i])));

  const float sampledRssi = cc1101.getRSSI();
  if (sampledRssi > framePeakRssi_) framePeakRssi_ = sampledRssi;
  const float frameRssi = framePeakRssi_;
  framePeakRssi_ = -127.0F;
  diagnostics_.rawCandidates++;
  diagnostics_.completedRawBursts++;
  diagnostics_.lastCompletedPulseCount = count;
  diagnostics_.lastCompletedDurationUs = totalDuration;

  String rejectReason;
  const bool learningNow = learnCapture.state == LearnState::WAITING_FOR_SIGNAL;
  bool frameValid = validateFrame(candidateRaw, count, totalDuration, rejectReason);
  ProtocolDecodeResult integrityDecoded;
  bool strongProtocolIntegrity = false;

  // Close-range AGC distortion can make a genuine 2GIG packet fail the
  // generic pulse-cluster checks. For door-sized frames, let the protocol's
  // channel-specific CRC-16 override that weaker morphology filter.
  if (count >= 50 && totalDuration >= 14000 &&
      totalDuration <= MAX_FRAME_DURATION_US && (!frameValid || learningNow)) {
    diagnostics_.decoderAttempts++;
    integrityDecoded = protocolDecode(candidateRaw, count);
    strongProtocolIntegrity = protocolProvidesStrongIntegrity(integrityDecoded);
    if (!frameValid && strongProtocolIntegrity) {
      frameValid = true;
      rejectReason = "accepted_protocol_crc";
    }
  }

  if (frameValid && !learningNow &&
      count < MIN_MONITOR_PULSES && totalDuration < MIN_MONITOR_DURATION_US) {
    frameValid = false;
    rejectReason = "background_short_frame";
    diagnostics_.backgroundFilteredFrames++;
  }

  if (!frameValid) {
    if (rejectReason == "frame_too_short") diagnostics_.shortDurationRejected++;
    if (rejectReason == "frame_too_long") diagnostics_.excessiveDurationRejected++;
    if (learningNow) {
      analyzerProcess(candidateRaw, count, totalDuration,
          activeConfig().frequencyMHz, frameRssi, false, rejectReason);
    }
    diagnostics_.rejectedFrames++;
    diagnostics_.lastRejectReason = rejectReason;
    if (learnCapture.state == LearnState::WAITING_FOR_SIGNAL) {
      learnCapture.rejectedDuringLearn++;
      learnCapture.lastRejectReason = rejectReason;
    }
    if ((diagnostics_.rejectedFrames % 10) == 1) {
      Serial.print("RAW rejected: "); Serial.print(rejectReason);
      Serial.print(", "); Serial.print(count); Serial.print(" pulses, ");
      Serial.print(totalDuration); Serial.println(" us");
    }
    return;
  }

  analyzerProcess(candidateRaw, count, totalDuration,
      activeConfig().frequencyMHz, frameRssi, true, "accepted");
  diagnostics_.acceptedFrames++;
  for (uint16_t i = 0; i < count; i++) lastRaw[i] = candidateRaw[i];
  lastFrame.available = true;
  lastFrame.sequence++;
  lastFrame.pulseCount = count;
  lastFrame.durationUs = totalDuration;
  lastFrame.rssiDbm = frameRssi;
  lastFrame.receivedAtMs = millis();

  Serial.print("RAW frame #"); Serial.print(lastFrame.sequence);
  Serial.print(" accepted: "); Serial.print(count); Serial.print(" pulses, ");
  Serial.print(totalDuration); Serial.print(" us, RSSI ");
  Serial.print(frameRssi, 1); Serial.println(" dBm");

  if (learnCapture.state == LearnState::WAITING_FOR_SIGNAL) {
    // RSSI is polled by the main loop every 20 ms, but a 2GIG packet is only
    // about 16 ms long. The sample after the closing edge can therefore be
    // the idle noise level rather than the packet peak. A channel-specific
    // CRC is a reliable integrity gate and must not be rejected by that stale
    // RSSI comparison; unknown/generic signals still require adequate SNR.
    if (!strongProtocolIntegrity && !validateLearnSignal(frameRssi, rejectReason)) {
      learnCapture.rejectedDuringLearn++;
      learnCapture.lastRejectReason = rejectReason;
      Serial.print("LEARN rejected: "); Serial.println(rejectReason);
      return;
    }
    for (uint16_t i = 0; i < count; i++) learnRaw[i] = candidateRaw[i];
    learnCapture.state = LearnState::PREVIEW_READY;
    learnCapture.available = true;
    learnCapture.sequence++;
    learnCapture.pulseCount = count;
    learnCapture.durationUs = totalDuration;
    learnCapture.rssiDbm = frameRssi;
    learnCapture.frequencyMHz = activeConfig().frequencyMHz;
    learnCapture.capturedAtMs = millis();
    learnCapture.lastRejectReason = "";
    Serial.print("LEARN preview ready: "); Serial.print(count); Serial.println(" pulses");
  }
}

// ── Receive / send / learn (unchanged APIs) ────────────────────────────────

bool RadioManager::startReceive() {
  if (!initialized_) return false;
  if (mode_ == RadioMode::RX) return true;

  detachInterrupt(digitalPinToInterrupt(OPENRF_CC1101_GDO0_PIN));
  pinMode(OPENRF_CC1101_GDO0_PIN, INPUT);

  lastError_ = cc1101.receiveDirectAsync();
  if (lastError_ != RADIOLIB_ERR_NONE) { mode_ = RadioMode::ERROR; return false; }
#ifdef ESP32
  if (!verifyCc1101ReceiveConfig(diagnostics_)) {
    mode_ = RadioMode::ERROR;
    return false;
  }
#endif
  noInterrupts();
  rxCount = 0; frameReady = false; captureEnabled = true;
  lastLevel = digitalRead(OPENRF_CC1101_GDO0_PIN); lastEdgeUs = micros();
  interrupts();
  framePeakRssi_ = -127.0F;
  attachInterrupt(digitalPinToInterrupt(OPENRF_CC1101_GDO0_PIN), gdo0ISR, CHANGE);
  diagnostics_.captureBackend = "gpio_isr";
  diagnostics_.captureActive = true;
  mode_ = RadioMode::RX;
  if (activeProfile_ == RadioProfile::TwoGig345 && !radioLocked_) {
    homeProfileVerified_ = true;
  }
  return true;
}

bool RadioManager::stopReceive() {
  if (!initialized_) return false;
  detachInterrupt(digitalPinToInterrupt(OPENRF_CC1101_GDO0_PIN));
  diagnostics_.captureActive = false;
  noInterrupts(); captureEnabled = false; rxCount = 0; frameReady = false; interrupts();
  lastError_ = cc1101.standby();
  if (lastError_ != RADIOLIB_ERR_NONE) { mode_ = RadioMode::ERROR; return false; }
  mode_ = RadioMode::IDLE;
  return true;
}

void RadioManager::waitUs(uint32_t durationUs) {
  const uint32_t started = micros();
  uint32_t lastWatchdogFeed = started;
  while (static_cast<uint32_t>(micros() - started) < durationUs) {
    yield();
    const uint32_t now = micros();
    if (static_cast<uint32_t>(now - lastWatchdogFeed) >= 250000UL) {
      runtimeGuardFeed();
      lastWatchdogFeed = now;
    }
  }
}

bool RadioManager::sendRaw(const int16_t* pulses, uint16_t pulseCount, uint8_t repeats) {
  if (!initialized_) return false;
  return sendRawAtFrequency(pulses, pulseCount, repeats,
                            activeConfig().frequencyMHz, "RAW transmit");
}

bool RadioManager::testSendLearnCapture(uint8_t repeats) {
  if (!learnCapture.available ||
      (learnCapture.state != LearnState::PREVIEW_READY &&
       learnCapture.state != LearnState::ACCEPTED_RAM)) return false;
  const float frequencyMHz = learnCapture.frequencyMHz > 0.0F
      ? learnCapture.frequencyMHz : activeConfig().frequencyMHz;

  // A timed RF Lab capture keeps the radio leased while its preview is shown.
  // End that lease first, preserve the RAM preview, then use the same bounded
  // transmit-and-restore path as every other RF command.
  if (temporaryCaptureActive_) {
    temporaryCaptureActive_ = false;
    temporaryOperationEndMs_ = 0;
    if (!returnToTwoGig()) return false;
  }
  return sendRawAtFrequency(learnRaw, learnCapture.pulseCount, repeats,
                            frequencyMHz, "Learn test transmission");
}

bool RadioManager::isInitialized() const { return initialized_; }
bool RadioManager::isReceiving() const { return initialized_ && mode_ == RadioMode::RX; }
float RadioManager::getRSSI() { return (!initialized_ || mode_ != RadioMode::RX) ? -127.0F : lastRssi_; }
float RadioManager::getFrequency() const { return activeConfig().frequencyMHz; }
const char* RadioManager::getChipName() const { return "CC1101"; }
const char* RadioManager::getModeName() const {
  switch (mode_) {
    case RadioMode::IDLE: return "IDLE";
    case RadioMode::RX: return "RX";
    case RadioMode::TX: return "TX";
    case RadioMode::ERROR: return "ERROR";
    default: return "OFFLINE";
  }
}
int16_t RadioManager::getLastError() const { return lastError_; }
RawFrameInfo RadioManager::getLastFrameInfo() const { return lastFrame; }
uint16_t RadioManager::copyLastRaw(int16_t* destination, uint16_t capacity) const {
  if (!destination || capacity == 0 || !lastFrame.available) return 0;
  const uint16_t count = min(lastFrame.pulseCount, capacity);
  noInterrupts(); for (uint16_t i = 0; i < count; i++) destination[i] = lastRaw[i]; interrupts();
  return count;
}
bool RadioManager::hasRawFrame() const { return lastFrame.available; }

bool RadioManager::startLearning() {
  if (!initialized_ || mode_ != RadioMode::RX ||
      (radioLocked_ && temporaryCaptureActive_)) return false;
  learnCapture = LearnCaptureInfo{};
  learnCapture.state = LearnState::WAITING_FOR_SIGNAL;
  learnCapture.frequencyMHz = activeConfig().frequencyMHz;
  learnCapture.noiseFloorDbm = cc1101.getRSSI();
  diagnostics_.lastNoiseFloorDbm = learnCapture.noiseFloorDbm;
  noInterrupts();
  rxCount = 0; frameReady = false; lastEdgeUs = micros();
  lastLevel = digitalRead(OPENRF_CC1101_GDO0_PIN);
  interrupts();
  Serial.print("LEARN started, noise floor: ");
  Serial.print(learnCapture.noiseFloorDbm, 1); Serial.println(" dBm");
  return true;
}

bool RadioManager::acceptLearnCapture() {
  if (learnCapture.state != LearnState::PREVIEW_READY || !learnCapture.available) return false;
  learnCapture.state = LearnState::ACCEPTED_RAM;
  Serial.println("LEARN capture accepted in RAM");
  return true;
}
bool RadioManager::discardLearnCapture() {
  if (learnCapture.state == LearnState::IDLE) return false;
  learnCapture = LearnCaptureInfo{};
  Serial.println("LEARN capture discarded");
  return true;
}
LearnCaptureInfo RadioManager::getLearnCaptureInfo() const { return learnCapture; }
uint16_t RadioManager::copyLearnRaw(int16_t* destination, uint16_t capacity) const {
  if (!destination || capacity == 0 || !learnCapture.available) return 0;
  const uint16_t count = min(learnCapture.pulseCount, capacity);
  noInterrupts(); for (uint16_t i = 0; i < count; i++) destination[i] = learnRaw[i]; interrupts();
  return count;
}
const char* RadioManager::getLearnStateName() const {
  switch (learnCapture.state) {
    case LearnState::WAITING_FOR_SIGNAL: return "WAITING_FOR_SIGNAL";
    case LearnState::PREVIEW_READY: return "PREVIEW_READY";
    case LearnState::ACCEPTED_RAM: return "ACCEPTED_RAM";
    default: return "IDLE";
  }
}
RadioDiagnostics RadioManager::getDiagnostics() const {
  RadioDiagnostics snapshot = diagnostics_;
  noInterrupts();
  snapshot.gpioEdgesObserved = gpioEdgesObserved;
  snapshot.pulseBufferOverflows = pulseBufferOverflows;
  interrupts();
  if (homeProfileUnavailableActive_) {
    snapshot.homeProfileUnavailableMs += millis() - homeProfileUnavailableStartedMs_;
  }
  return snapshot;
}

void RadioManager::recordLoopTime(uint32_t startedUs) {
  const uint32_t elapsedUs = micros() - startedUs;
  diagnostics_.lastLoopTimeUs = elapsedUs;
  if (elapsedUs > diagnostics_.maxLoopTimeUs) diagnostics_.maxLoopTimeUs = elapsedUs;
}

void RadioManager::recordHomeProfileAvailability() {
  const uint32_t nowMs = millis();
  if (!homeProfileVerified_) {
    if (!homeProfileUnavailableActive_) {
      homeProfileUnavailableActive_ = true;
      homeProfileUnavailableStartedMs_ = nowMs;
    }
    return;
  }
  if (homeProfileUnavailableActive_) {
    diagnostics_.homeProfileUnavailableMs += nowMs - homeProfileUnavailableStartedMs_;
    homeProfileUnavailableActive_ = false;
    homeProfileUnavailableStartedMs_ = 0;
  }
}

void RadioManager::noteDecoderAttempt() { diagnostics_.decoderAttempts++; }

void RadioManager::noteCrcValid2Gig(uint64_t code, uint8_t repeats) {
  const uint8_t packetCount = repeats ? repeats : 1;
  diagnostics_.crcValid2GigPackets += packetCount;
  diagnostics_.lastDecodedChannel = static_cast<uint8_t>((code >> 44) & 0x0F);
  const uint32_t deviceId = static_cast<uint32_t>((code >> 24) & 0xFFFFF);
  diagnostics_.lastDecodedEvent = static_cast<uint8_t>((code >> 16) & 0xFF);
  diagnostics_.lastDecodedRepeats = packetCount;
  diagnostics_.lastDecodedContactOpen =
      twoGigContactOpen(diagnostics_.lastDecodedEvent);
  diagnostics_.lastDecodedAtMs = millis();
  char deviceBuffer[8];
  snprintf(deviceBuffer, sizeof(deviceBuffer), "%05X", deviceId);
  diagnostics_.lastDecodedDeviceId = deviceBuffer;
  char codeBuffer[17];
  snprintf(codeBuffer, sizeof(codeBuffer), "%04X%08X",
           static_cast<uint16_t>(code >> 32), static_cast<uint32_t>(code));
  diagnostics_.lastDecodedCode = codeBuffer;
}

void RadioManager::noteDuplicatePacketsSuppressed(uint8_t count) {
  diagnostics_.duplicatePacketsSuppressed += count ? count : 1;
}

void RadioManager::noteLearnedSlotMatches(uint8_t count) {
  diagnostics_.learnedSlotMatches += count ? count : 1;
}

void RadioManager::noteMqttEventPublished() { diagnostics_.mqttEventsPublished++; }

void RadioManager::resetPipelineDiagnostics() {
  noInterrupts();
  gpioEdgesObserved = 0;
  pulseBufferOverflows = 0;
  interrupts();
  diagnostics_.completedRawBursts = 0;
  diagnostics_.shortDurationRejected = 0;
  diagnostics_.excessiveDurationRejected = 0;
  diagnostics_.decoderAttempts = 0;
  diagnostics_.crcValid2GigPackets = 0;
  diagnostics_.duplicatePacketsSuppressed = 0;
  diagnostics_.learnedSlotMatches = 0;
  diagnostics_.mqttEventsPublished = 0;
  diagnostics_.lastCompletedPulseCount = 0;
  diagnostics_.lastCompletedDurationUs = 0;
  diagnostics_.lastDecodedDeviceId = "";
  diagnostics_.lastDecodedCode = "";
  diagnostics_.lastDecodedChannel = 0;
  diagnostics_.lastDecodedEvent = 0;
  diagnostics_.lastDecodedRepeats = 0;
  diagnostics_.lastDecodedContactOpen = false;
  diagnostics_.lastDecodedAtMs = 0;
  diagnostics_.rawCandidates = 0;
  diagnostics_.acceptedFrames = 0;
  diagnostics_.rejectedFrames = 0;
  diagnostics_.backgroundFilteredFrames = 0;
  diagnostics_.lastRejectReason = "";
  analyzerReset();
}
