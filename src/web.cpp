#include <Arduino.h>
#include <ArduinoJson.h>
#ifdef ESP32
  #include <WebServer.h>
  #include <WiFi.h>
  #include <LittleFS.h>
  #include <Update.h>
#else
  #include <ESP8266WebServer.h>
  #include <ESP8266WiFi.h>
  #include <LittleFS.h>
  #include <Updater.h>
#endif

#include "config.h"
#include "version.h"
#include "radio.h"
#include "rf_policy.h"
#include "hardware.h"
#include "storage.h"
#include "rxslots.h"
#include "scratch.h"
#include "mqtt.h"
#include "wifi.h"
#include "runtime_guard.h"
#include "scan.h"
#include "backup.h"
#include "analyzer.h"
#include "web_auth.h"
#include "upload_policy.h"
#include "web.h"
#include "builtin_page.h"

#ifdef ESP32
WebServer server(80);
using OpenRfHandler = WebServer::THandlerFunction;
#else
ESP8266WebServer server(80);
using OpenRfHandler = ESP8266WebServer::THandlerFunction;
#endif

namespace {
bool restartScheduled = false;
uint32_t restartAtMs = 0;
bool otaUploadOk = false;
String otaUploadMessage;
bool backupUploadOk = false;
String backupUploadMessage;
bool fsUploadOk = false;
String fsUploadMessage;
bool fsUploadAuthorized = false;
File backupUploadFile;
bool uiUploadOk = false;
String uiUploadMessage;
File uiUploadFile;
String uiUploadPath;
bool uploadRequestAuthorized = false;
bool otaUploadRejected = false;
bool otaUpdateStarted = false;
size_t otaUploadLimit = 0;
bool backupUploadRejected = false;
size_t backupUploadLimit = 0;
bool fsUploadRejected = false;
bool fsUpdateStarted = false;
size_t fsUploadLimit = 0;
bool uiUploadRejected = false;
size_t uiUploadLimit = 0;
constexpr const char* BACKUP_UPLOAD_PATH = "/openrf-backup-upload.tmp";
constexpr const char* UI_UPLOAD_TEMP_PATH = "/openrf-ui-upload.tmp";
constexpr size_t MAX_UI_UPLOAD_BYTES = 64UL * 1024UL;

void scheduleRestart(uint32_t delayMs, const __FlashStringHelper* reason);

String uint64Hex(uint64_t value) {
  if (value == 0) return "0";
  char buffer[17];
  buffer[16] = '\0';
  int index = 16;
  constexpr char digits[] = "0123456789ABCDEF";
  while (value && index > 0) {
    buffer[--index] = digits[value & 0x0F];
    value >>= 4;
  }
  return String(&buffer[index]);
}


void sendJsonError(uint16_t statusCode, const String& message) {
  JsonDocument doc;
  doc["success"] = false;
  doc["message"] = message;

  String output;
  serializeJson(doc, output);
  server.send(statusCode, "application/json", output);
}


void sendJsonDoc(uint16_t statusCode, JsonDocument& doc) {
  String output; serializeJson(doc, output); server.send(statusCode, "application/json", output);
}

bool requireWebAuth() {
  if (!webAuthTokenIsValid(config.webToken.c_str())) {
    server.send(503, "text/plain", "Management authentication is not configured");
    return false;
  }
  if (!server.authenticate("admin", config.webToken.c_str())) {
    server.requestAuthentication(BASIC_AUTH, "OpenRF Platform");
    return false;
  }
  return true;
}

OpenRfHandler authenticatedHandler(OpenRfHandler handler) {
  return [handler]() {
    if (requireWebAuth()) handler();
  };
}

OpenRfHandler authenticatedUploadHandler(OpenRfHandler handler) {
  return [handler]() {
    const HTTPUploadStatus status = server.upload().status;
    if (status == UPLOAD_FILE_START) {
      uploadRequestAuthorized = webAuthTokenIsValid(config.webToken.c_str()) &&
                                server.authenticate("admin", config.webToken.c_str());
    }
    if (!uploadRequestAuthorized) return;
    handler();
    if (status == UPLOAD_FILE_END || status == UPLOAD_FILE_ABORTED) {
      uploadRequestAuthorized = false;
    }
  };
}

size_t littleFsTotalBytes() {
#ifdef ESP32
  return LittleFS.totalBytes();
#else
  FSInfo info;
  return LittleFS.info(info) ? info.totalBytes : 0;
#endif
}

bool uploadChunkFits(const HTTPUpload& upload, size_t limitBytes) {
  return webUploadFits(upload.totalSize, upload.currentSize, limitBytes);
}

void serveFile(const char* path, const char* contentType) {
  if (!LittleFS.exists(path)) {
    server.send(404, "text/plain", String(path) + " not found");
    return;
  }

  File file = LittleFS.open(path, "r");
  if (!file) {
    server.send(500, "text/plain", String(path) + " could not be opened");
    return;
  }
  // streamFile() can hold the ESP32 loop task for several seconds when a
  // tablet requests the larger beginner UI over a slow Wi-Fi link. Send
  // bounded chunks so the runtime guard and radio loop continue to run.
  server.setContentLength(file.size());
  server.send(200, contentType, "");
  uint8_t buffer[1024];
  while (file.available()) {
    const size_t count = file.read(buffer, sizeof(buffer));
    if (count == 0) break;
    server.sendContent(reinterpret_cast<const char*>(buffer), count);
    runtimeGuardFeed();
    yield();
  }
  file.close();
}

void handleRoot() {
  if (LittleFS.exists("/index.html")) {
    serveFile("/index.html", "text/html");
  } else {
    server.send_P(200, "text/html", BUILTIN_CONFIG_HTML);
  }
}

void handleStatusApi() {
  JsonDocument doc;

  doc["device"] = "OpenRF Platform";
  doc["hostname"] = config.hostname;
  doc["version"] = FW_VERSION;
  doc["firmware_sha"] = OPENRF_BUILD_SHA;
  doc["wifi_mode"] = wifiModeName();
  doc["ip"] = wifiIpAddress();
  doc["sta_connected"] = wifiStationConnected();
  doc["mqtt_enabled"] = config.mqttEnabled;
  doc["mqtt_connected"] = mqttIsConnected();
  doc["mqtt_state"] = mqttStateName();
  doc["mqtt_base_topic"] = mqttBaseTopic();
  doc["radio"] = Radio.getModeName();
  doc["slots"] = 30;
  doc["storage_reformatted"] = storageWasReformatted();
  doc["uptime_seconds"] = millis() / 1000UL;
  doc["free_heap"] = ESP.getFreeHeap();
#ifdef ESP8266
  doc["max_free_block"] = ESP.getMaxFreeBlockSize();
  doc["heap_fragmentation_percent"] = ESP.getHeapFragmentation();
#else
  doc["max_free_block"] = ESP.getMaxAllocHeap();
  doc["heap_fragmentation_percent"] = 0;
#endif
#ifdef ESP8266
  doc["reset_reason"] = ESP.getResetReason();
#else
  doc["reset_reason"] = runtimeGuardResetReason();
#endif

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}


void handleRadioApi() {
  RadioStatus status = Radio.getStatus();

  JsonDocument doc;
  doc["initialized"] = Radio.isInitialized();
  doc["chip"] = Radio.getChipName();
  doc["frequency_mhz"] = Radio.getFrequency();
  doc["mode"] = Radio.getModeName();
  doc["receiving"] = Radio.isReceiving();
  doc["rssi_dbm"] = Radio.getRSSI();
  doc["last_error"] = Radio.getLastError();
  doc["modulation"] = "OOK";

  // Profile status
  doc["active_profile"] = Radio.profileName(status.activeProfile);
  doc["radio_mode"] = doc["mode"];
  doc["two_gig_monitoring"] = status.twoGigMonitoring;
  doc["temporary_mode"] = status.temporaryMode;
  doc["home_profile_verified"] = status.homeProfileVerified;
  doc["restore_pending"] = status.restorePending;
  doc["restore_attempts"] = status.restoreAttempts;
  doc["temporary_mode_remaining_ms"] = status.temporaryModeRemainingMs;
  doc["operation_name"] = status.operationName;
  doc["operation_frequency_mhz"] = status.operationFrequencyMHz;
  doc["last_profile_switch_ms"] = status.temporaryMode ? (millis() - status.lastProfileSwitchMs) : 0;

  JsonDocument operation;
  operation["success"] = status.lastOperation.success;
  operation["restored"] = status.lastOperation.restored;
  operation["work_succeeded"] = status.lastOperation.workSucceeded;
  operation["name"] = status.lastOperation.name;
  operation["message"] = status.lastOperation.message;
  operation["frequency_mhz"] = status.lastOperation.frequencyMHz;
  operation["home_unavailable_ms"] = status.lastOperation.homeUnavailableMs;
  operation["completed_at_ms"] = status.lastOperation.completedAtMs;
  doc["last_operation"] = operation;

  // Fan status
  JsonDocument fanResult;
  fanResult["success"] = status.lastFanResult.success;
  fanResult["message"] = status.lastFanResult.message;
  fanResult["two_gig_unavailable_ms"] = status.lastFanResult.twoGigUnavailableMs;
  doc["last_fan_result"] = fanResult;

  // Fan capture
  doc["fan_capture_active"] = Radio.isFanCaptureActive();
  if (Radio.isFanCaptureActive()) {
    doc["fan_capture_remaining_ms"] = Radio.fanCaptureRemainingMs();
    doc["fan_capture_ready"] = Radio.isFanCaptureReady();
  }

  RadioDiagnostics diag = Radio.getDiagnostics();
  JsonDocument probe;
  probe["partnum"] = diag.probePartnum;
  probe["version"] = diag.probeVersion;
  probe["status_byte"] = diag.probeStatusByte;
  probe["sample_count"] = diag.probeSampleCount;
  probe["ready_samples"] = diag.probeReadySamples;
  probe["valid_samples"] = diag.probeValidSamples;
  JsonArray partnumSamples = probe["partnum_samples"].to<JsonArray>();
  JsonArray versionSamples = probe["version_samples"].to<JsonArray>();
  JsonArray statusSamples = probe["status_samples"].to<JsonArray>();
  for (uint8_t sample = 0; sample < diag.probeSampleCount; ++sample) {
    partnumSamples.add(diag.probePartnumSamples[sample]);
    versionSamples.add(diag.probeVersionSamples[sample]);
    statusSamples.add(diag.probeStatusSamples[sample]);
  }
  probe["diagnosis"] = diag.probeDiagnosis;
  probe["passed"] = diag.probePassed;
  probe["iocfg0"] = diag.probeIocfg0;
  probe["pktctrl0"] = diag.probePktctrl0;
  probe["mdmcfg2"] = diag.probeMdmcfg2;
  probe["receive_config_verified"] = diag.receiveConfigVerified;
  probe["gdo0_gpio"] = OPENRF_CC1101_GDO0_PIN;
  probe["gdo0_function"] = diag.gdo0Function;
  probe["gdo0_inverted"] = diag.gdo0Inverted;
#ifdef ESP32
  probe["spi_sck_gpio"] = OPENRF_CC1101_SCK_PIN;
  probe["spi_miso_gpio"] = OPENRF_CC1101_MISO_PIN;
  probe["spi_mosi_gpio"] = OPENRF_CC1101_MOSI_PIN;
  probe["spi_cs_gpio"] = OPENRF_CC1101_CS_PIN;
#endif
  doc["probe"] = probe;
  doc["capture_backend"] = diag.captureBackend;
  doc["capture_active"] = diag.captureActive;

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}


void handleRadioRawApi() {
  const RawFrameInfo info = Radio.getLastFrameInfo();

  if (!info.available) {
    JsonDocument doc;
    doc["available"] = false;
    doc["firmware_sha"] = OPENRF_BUILD_SHA;
    doc["pulse_count"] = 0;
    doc["message"] = "No RAW frame received yet";

    String output;
    serializeJson(doc, output);
    server.send(200, "application/json", output);
    return;
  }

  const uint16_t copied = Radio.copyLastRaw(openrfScratch, OPENRF_MAX_RAW_PULSES);

  String output;
  output.reserve(256 + copied * 7);
  output += "{\"available\":true";
  output += ",\"firmware_sha\":\"" OPENRF_BUILD_SHA "\"";
  output += ",\"sequence\":" + String(info.sequence);
  output += ",\"pulse_count\":" + String(copied);
  output += ",\"duration_us\":" + String(info.durationUs);
  output += ",\"rssi_dbm\":" + String(info.rssiDbm, 1);
  output += ",\"age_ms\":" + String(millis() - info.receivedAtMs);
  output += ",\"raw\":[";

  for (uint16_t i = 0; i < copied; i++) {
    if (i > 0) output += ',';
    output += String(openrfScratch[i]);
    if ((i & 0x3F) == 0) {
      runtimeGuardFeed();
      yield();
    }
  }

  output += "]}";
  server.send(200, "application/json", output);
}


void sendSuccess(const String& message) {
  JsonDocument doc;
  doc["success"] = true;
  doc["message"] = message;
  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleLearnStatusApi() {
  const LearnCaptureInfo info = Radio.getLearnCaptureInfo();
  JsonDocument doc;
  doc["state"] = Radio.getLearnStateName();
  doc["available"] = info.available;
  doc["sequence"] = info.sequence;
  doc["pulse_count"] = info.pulseCount;
  doc["duration_us"] = info.durationUs;
  doc["rssi_dbm"] = info.rssiDbm;
  doc["age_ms"] = info.capturedAtMs > 0 ? millis() - info.capturedAtMs : 0;
  doc["persistent"] = false;
  doc["noise_floor_dbm"] = info.noiseFloorDbm;
  doc["frequency_mhz"] = info.frequencyMHz;
  doc["rejected_during_learn"] = info.rejectedDuringLearn;
  doc["last_reject_reason"] = info.lastRejectReason;

  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleLearnRawApi() {
  const LearnCaptureInfo info = Radio.getLearnCaptureInfo();
  if (!info.available) {
    sendJsonError(404, "No Learn preview is available");
    return;
  }

  const uint16_t copied = Radio.copyLearnRaw(openrfScratch, OPENRF_MAX_RAW_PULSES);
  String output;
  output.reserve(256 + copied * 7);
  output += "{\"available\":true";
  output += ",\"state\":\"" + String(Radio.getLearnStateName()) + "\"";
  output += ",\"pulse_count\":" + String(copied);
  output += ",\"duration_us\":" + String(info.durationUs);
  output += ",\"rssi_dbm\":" + String(info.rssiDbm, 1);
  output += ",\"raw\":[";
  for (uint16_t i = 0; i < copied; i++) {
    if (i > 0) output += ',';
    output += String(openrfScratch[i]);
    if ((i & 0x3F) == 0) {
      runtimeGuardFeed();
      yield();
    }
  }
  output += "]}";
  server.send(200, "application/json", output);
}

void handleLearnStartApi() {
  if (!Radio.startLearning()) {
    sendJsonError(409, "Radio is not ready for learning");
    return;
  }
  sendSuccess("Learning started. Press the remote button once.");
}

void handleLearnAcceptApi() {
  if (!Radio.acceptLearnCapture()) {
    sendJsonError(409, "No preview is ready to accept");
    return;
  }
  sendSuccess("Capture accepted in RAM. Persistent slot storage is not enabled yet.");
}

void handleLearnDiscardApi() {
  if (!Radio.discardLearnCapture()) {
    sendJsonError(409, "There is no active Learn capture");
    return;
  }
  sendSuccess("Learn capture discarded");
}


void handleLearnTestSendApi() {
  if (!Radio.testSendLearnCapture(config.replayCount)) {
    sendJsonError(409, "No valid Learn preview is ready, or TX failed");
    return;
  }
  sendSuccess("Test transmission completed and RAW receiver restored");
}

void handleRfProfilesApi() {
  JsonDocument doc;
  doc["home_profile"] = "2gig_345";
  doc["home_frequency_mhz"] = OPENRF_2GIG_FREQUENCY_MHZ;
  doc["normal_mode"] = "continuous 2GIG door monitoring";
  doc["automatic_scanning"] = false;
  doc["rtl_sdr_equivalent"] = false;
  doc["honest_limit"] = "CC1101 narrowband OOK timing capture; no IQ or wideband waterfall";

  JsonArray bands = doc["supported_bands"].to<JsonArray>();
  for (const RfFrequencyBand band : {RfFrequencyBand::Low300To348,
                                     RfFrequencyBand::Mid387To464,
                                     RfFrequencyBand::High779To928}) {
    JsonObject item = bands.add<JsonObject>();
    item["name"] = rfFrequencyBandName(band);
    item["receive_and_replay"] = true;
  }

  JsonArray presets = doc["presets"].to<JsonArray>();
  for (const float frequencyMHz : {315.0F, 345.0F, 433.92F, 868.35F, 915.0F}) {
    JsonObject item = presets.add<JsonObject>();
    item["frequency_mhz"] = frequencyMHz;
    item["kind"] = rfFrequencyKind(frequencyMHz) == RfFrequencyKind::Home345
        ? "home" : (rfFrequencyKind(frequencyMHz) == RfFrequencyKind::Fan433
        ? "fan" : "generic");
  }
  sendJsonDoc(200, doc);
}

void handleRfCaptureStatusApi() {
  const RadioStatus status = Radio.getStatus();
  const LearnCaptureInfo learn = Radio.getLearnCaptureInfo();
  JsonDocument doc;
  doc["active"] = Radio.isTemporaryOperationActive();
  doc["operation_name"] = status.operationName;
  doc["frequency_mhz"] = status.operationFrequencyMHz;
  doc["remaining_ms"] = status.temporaryModeRemainingMs;
  doc["home_profile_verified"] = status.homeProfileVerified;
  doc["restore_pending"] = status.restorePending;
  doc["learn_state"] = Radio.getLearnStateName();
  doc["preview_available"] = learn.available;
  doc["preview_frequency_mhz"] = learn.frequencyMHz;
  doc["preview_pulses"] = learn.pulseCount;
  doc["preview_duration_us"] = learn.durationUs;
  sendJsonDoc(200, doc);
}

void handleRfCaptureStartApi() {
  if (!server.hasArg("plain")) {
    sendJsonError(400, "Missing JSON request body");
    return;
  }
  JsonDocument body;
  if (deserializeJson(body, server.arg("plain"))) {
    sendJsonError(400, "Invalid JSON");
    return;
  }
  if (rxSlotLearningId() != 0) {
    sendJsonError(409, "Finish 2GIG sensor enrollment before starting a generic RF capture");
    return;
  }

  const float frequencyMHz = body["frequency_mhz"] | OPENRF_FAN_FREQUENCY_MHZ;
  const uint32_t durationSeconds = body["duration_seconds"] | 30;
  const uint32_t durationMs = constrain(durationSeconds, 1UL, 60UL) * 1000UL;
  String label = body["label"] | "RF capture";
  label.trim();
  if (label.length() == 0) label = "RF capture";
  if (!Radio.beginCaptureAtFrequency(frequencyMHz, durationMs, label.c_str())) {
    sendJsonError(409, "Radio is busy, the frequency is unsupported, or capture could not start");
    return;
  }

  JsonDocument response;
  response["success"] = true;
  response["frequency_mhz"] = frequencyMHz;
  response["duration_seconds"] = durationMs / 1000UL;
  response["warning"] = "2GIG door monitoring is paused during this short capture window";
  sendJsonDoc(200, response);
  mqttPublishStatus();
}

void handleRfCaptureCancelApi() {
  const bool ok = Radio.cancelTemporaryOperation();
  JsonDocument doc;
  doc["success"] = ok;
  doc["message"] = ok ? "Capture cancelled and home profile restored"
                      : "No active temporary capture is available to cancel";
  sendJsonDoc(ok ? 200 : 404, doc);
  mqttPublishStatus();
}

void addScanStatusToJson(JsonDocument& doc) {
  const ScanStatus status = scanGetStatus();
  doc["state"] = scanStateName(status.state);
  doc["active"] = scanIsActive();
  // ScanStatus is copied out of the controller. Force ArduinoJson to own
  // these strings instead of retaining mutable pointers into the stack copy.
  doc["label"] = String(status.label);
  doc["message"] = String(status.message);
  doc["receive_only"] = status.receiveOnly;
  doc["home_profile_verified"] = status.homeProfileVerified;
  doc["current_index"] = status.currentIndex;
  doc["completed_count"] = status.completedCount;
  doc["current_remaining_ms"] = status.currentRemainingMs;
  doc["sequence"] = status.sequence;
  doc["dwell_ms"] = status.plan.dwellMs;
  doc["permit_home_profile"] = status.plan.permitHomeProfile;

  JsonArray frequencies = doc["frequencies_mhz"].to<JsonArray>();
  for (uint8_t i = 0; i < status.plan.count; ++i) {
    frequencies.add(status.plan.frequenciesMHz[i]);
  }

  JsonArray resultList = doc["results"].to<JsonArray>();
  for (uint8_t i = 0; i < status.completedCount && i < status.plan.count; ++i) {
    ScanResult result;
    if (!scanGetResult(i, result)) continue;
    JsonObject item = resultList.add<JsonObject>();
    item["index"] = result.index;
    item["frequency_mhz"] = result.frequencyMHz;
    item["dwell_ms"] = result.dwellMs;
    item["signal_seen"] = result.signalSeen;
    item["accepted"] = result.accepted;
    item["status"] = String(result.status);
    item["message"] = String(result.message);
    item["candidate_frames"] = result.candidateFrames;
    item["rssi_dbm"] = result.rssiDbm;
    item["noise_floor_dbm"] = result.noiseFloorDbm;
    item["pulse_count"] = result.pulseCount;
    item["duration_us"] = result.durationUs;
    item["repeat_count"] = result.repeatCount;
    item["quality"] = result.quality;
    item["decoded_frames"] = result.decodedFrames;
    item["unknown_frames"] = result.unknownFrames;
    item["decoder"] = "OpenRF universal decoder";
    item["decoder_version"] = FW_VERSION;
    item["analyzer_sequence"] = result.analyzerSequence;
    item["protocol"] = String(result.protocol);
    item["encoding"] = String(result.encoding);
  }
}

void handleRfScanStatusApi() {
  JsonDocument doc;
  addScanStatusToJson(doc);
  doc["honest_limit"] =
      "CC1101 receive-only narrowband stepping; no IQ or full-spectrum waterfall";
  sendJsonDoc(200, doc);
}

void handleRfScanStartApi() {
  ScanPlan plan = defaultScanPlan();
  String label = "Passive discovery scan";

  if (server.hasArg("plain") && server.arg("plain").length() > 0) {
    JsonDocument body;
    if (deserializeJson(body, server.arg("plain"))) {
      sendJsonError(400, "Invalid JSON");
      return;
    }

    if (body["label"].is<const char*>()) label = body["label"].as<String>();
    label.trim();
    if (label.length() == 0) label = "Passive discovery scan";
    if (label.length() > 32) label = label.substring(0, 32);

    if (body["dwell_seconds"].is<float>() || body["dwell_seconds"].is<int>()) {
      const float seconds = body["dwell_seconds"].as<float>();
      plan.dwellMs = static_cast<uint32_t>(seconds * 1000.0F);
    } else if (body["dwell_ms"].is<uint32_t>()) {
      plan.dwellMs = body["dwell_ms"].as<uint32_t>();
    }
    plan.permitHomeProfile = body["permit_home_profile"] | false;

    JsonVariant requested = body["frequencies_mhz"];
    if (!requested.isNull()) {
      if (!requested.is<JsonArray>()) {
        sendJsonError(400, "frequencies_mhz must be an array");
        return;
      }
      JsonArray values = requested.as<JsonArray>();
      uint8_t requestedCount = 0;
      for (JsonVariant value : values) {
        if (requestedCount < OPENRF_MAX_SCAN_FREQUENCIES) {
          plan.frequenciesMHz[requestedCount] = value.as<float>();
        }
        requestedCount++;
      }
      plan.count = requestedCount;
    }
  }

  if (!scanStart(plan, label.c_str())) {
    const String error = scanLastError();
    const bool busy = error == "scan_already_active" ||
                      error == "radio_busy_with_another_operation";
    sendJsonError(busy ? 409 : 400, error);
    return;
  }

  JsonDocument response;
  addScanStatusToJson(response);
  response["warning"] =
      "Receive-only scan; 345 MHz door monitoring pauses only during each explicit dwell";
  sendJsonDoc(202, response);
  mqttPublishStatus();
}

void handleRfScanCancelApi() {
  if (!scanCancel()) {
    sendJsonError(404, scanLastError());
    return;
  }
  JsonDocument response;
  addScanStatusToJson(response);
  response["success"] = true;
  response["message"] = "Cancellation requested; home receiver restoration is in progress";
  sendJsonDoc(202, response);
  mqttPublishStatus();
}


void handleAnalyzerApi() {
  const AnalyzerSnapshot a = analyzerGetSnapshot();
  JsonDocument doc;
  doc["available"] = a.available;
  doc["firmware_sha"] = OPENRF_BUILD_SHA;
  doc["sequence"] = a.sequence;
  doc["age_ms"] = a.available ? millis() - a.capturedAtMs : 0;
  doc["frequency_mhz"] = a.frequencyMHz;
  doc["rssi_dbm"] = a.rssiDbm;
  doc["pulse_count"] = a.pulseCount;
  doc["duration_us"] = a.durationUs;
  doc["accepted"] = a.accepted;
  doc["status"] = a.status;
  doc["reject_reason"] = a.rejectReason;
  doc["protocol"] = a.protocol;
  doc["encoding"] = a.encoding;
  doc["device_id"] = a.deviceId;
  doc["command"] = a.command;
  doc["symbol_count"] = a.symbolCount;
  doc["code_hex"] = a.symbolCount ? uint64Hex(a.code) : String("");
  doc["base_pulse_us"] = a.basePulseUs;
  doc["frame_count"] = a.frameCount;
  doc["quality"] = a.quality;
  doc["bitstream"] = a.bitstream;
  doc["min_pulse_us"] = a.minPulseUs;
  doc["max_pulse_us"] = a.maxPulseUs;
  doc["average_pulse_us"] = a.averagePulseUs;
  doc["shortest_class_us"] = a.shortestClassUs;
  doc["class_ratio"] = a.classRatio;
  doc["raw_truncated"] = a.rawPulseCount < a.pulseCount;
  JsonArray raw = doc["raw_pulses_us"].to<JsonArray>();
  for (uint16_t i = 0; i < a.rawPulseCount; i++) {
    raw.add(a.rawPulses[i]);
    if ((i & 0x3F) == 0) runtimeGuardFeed();
  }
  doc["decoded_frames"] = a.decodedFrames;
  doc["unknown_frames"] = a.unknownFrames;
  JsonArray classes = doc["pulse_classes_us"].to<JsonArray>();
  for (uint8_t i = 0; i < a.pulseClassCount; i++) {
    classes.add(a.pulseClasses[i]);
    runtimeGuardFeed();
  }
  const RadioDiagnostics d = Radio.getDiagnostics();
  doc["raw_candidates"] = d.rawCandidates;
  doc["accepted_frames"] = d.acceptedFrames;
  doc["rejected_frames"] = d.rejectedFrames;
  doc["background_filtered_frames"] = d.backgroundFilteredFrames;
  String output;
  serializeJson(doc, output);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", output);
}

void handleRadioDebugApi() {
  const RadioDiagnostics d = Radio.getDiagnostics();
  JsonDocument doc;
  doc["gpio_edges_observed"] = d.gpioEdgesObserved;
  doc["completed_raw_bursts"] = d.completedRawBursts;
  doc["bursts_rejected_short_duration"] = d.shortDurationRejected;
  doc["bursts_rejected_excessive_duration"] = d.excessiveDurationRejected;
  doc["pulse_buffer_overflows"] = d.pulseBufferOverflows;
  doc["decoder_attempts"] = d.decoderAttempts;
  doc["crc_valid_2gig_packets"] = d.crcValid2GigPackets;
  doc["duplicate_packets_suppressed"] = d.duplicatePacketsSuppressed;
  doc["learned_slot_matches"] = d.learnedSlotMatches;
  doc["mqtt_events_published"] = d.mqttEventsPublished;
  doc["last_completed_pulse_count"] = d.lastCompletedPulseCount;
  doc["last_completed_duration_us"] = d.lastCompletedDurationUs;
  JsonObject decoded = doc["last_decoded_2gig"].to<JsonObject>();
  decoded["available"] = d.lastDecodedAtMs != 0;
  decoded["age_ms"] = d.lastDecodedAtMs ? millis() - d.lastDecodedAtMs : 0;
  decoded["device_id"] = d.lastDecodedDeviceId;
  decoded["code"] = d.lastDecodedCode;
  decoded["channel"] = d.lastDecodedChannel;
  decoded["event"] = d.lastDecodedEvent;
  decoded["repeats"] = d.lastDecodedRepeats;
  decoded["contact_open"] = d.lastDecodedContactOpen;
  doc["raw_candidates"] = d.rawCandidates;
  doc["accepted_frames"] = d.acceptedFrames;
  doc["rejected_frames"] = d.rejectedFrames;
  doc["background_filtered_frames"] = d.backgroundFilteredFrames;
  doc["tx_count"] = d.txCount;
  doc["tx_errors"] = d.txErrors;
  doc["restore_failures"] = d.restoreFailures;
  doc["restore_successes"] = d.restoreSuccesses;
  doc["forced_restores"] = d.forcedRestores;
  doc["temporary_operation_timeouts"] = d.temporaryOperationTimeouts;
  doc["home_profile_unavailable_ms"] = d.homeProfileUnavailableMs;
  doc["last_loop_time_us"] = d.lastLoopTimeUs;
  doc["max_loop_time_us"] = d.maxLoopTimeUs;
  doc["last_noise_floor_dbm"] = d.lastNoiseFloorDbm;
  doc["last_reject_reason"] = d.lastRejectReason;
  doc["learn_state"] = Radio.getLearnStateName();
  doc["capture_backend"] = d.captureBackend;
  doc["capture_active"] = d.captureActive;
  doc["monitor_min_pulses"] = 40;
  doc["monitor_min_duration_us"] = 10000;
  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleRadioDebugResetApi() {
  Radio.resetPipelineDiagnostics();
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleSlotsApi() {
#ifdef ESP32
  // ESP32 has enough heap for the bounded 30-slot document. Sending one
  // response avoids keeping a chunked socket open while LittleFS is queried
  // and lets the normal WebServer lifecycle close the request cleanly.
  JsonDocument doc;
  JsonArray slots = doc["slots"].to<JsonArray>();
  uint8_t usedCount = 0;
  for (uint8_t i = 1; i <= OPENRF_SLOT_COUNT; i++) {
    runtimeGuardFeed();
    const SlotInfo info = storageGetSlotInfo(i);
    if (info.used) usedCount++;
    JsonObject slot = slots.add<JsonObject>();
    slot["id"] = static_cast<unsigned int>(i);
    slot["name"] = info.name;
    slot["used"] = info.used;
    slot["frequency_mhz"] = info.frequencyMHz;
    slot["pulse_count"] = info.pulseCount;
    slot["duration_us"] = info.durationUs;
    slot["fingerprint"] = info.fingerprint;
  }
  doc["count"] = static_cast<unsigned int>(OPENRF_SLOT_COUNT);
  doc["used_count"] = static_cast<unsigned int>(usedCount);
  String output;
  serializeJson(doc, output);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", output);
  runtimeGuardFeed();
  Serial.print(F("Slots API sent, used="));
  Serial.println(static_cast<unsigned int>(usedCount));
  return;
#else
  // Stream the JSON response in small chunks. This avoids building the full
  // 30-slot document in a single String, which can be truncated on ESP8266
  // when the heap is fragmented even though HTTP 200 has already been sent.
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");

  server.sendContent(F("{\"slots\":["));

  uint8_t usedCount = 0;
  for (uint8_t i = 1; i <= OPENRF_SLOT_COUNT; i++) {
    const SlotInfo info = storageGetSlotInfo(i);
    if (info.used) usedCount++;

    JsonDocument slotDoc;
    slotDoc["id"] = static_cast<unsigned int>(i);
    slotDoc["name"] = info.name;
    slotDoc["used"] = info.used;
    slotDoc["frequency_mhz"] = info.frequencyMHz;
    slotDoc["pulse_count"] = info.pulseCount;
    slotDoc["duration_us"] = info.durationUs;
    slotDoc["fingerprint"] = info.fingerprint;

    String chunk;
    chunk.reserve(220);
    serializeJson(slotDoc, chunk);
    if (i > 1) server.sendContent(F(","));
    server.sendContent(chunk);
    runtimeGuardFeed();
    yield();
  }

  String tail;
  tail.reserve(48);
  tail += F("],\"count\":");
  tail += String(static_cast<unsigned int>(OPENRF_SLOT_COUNT));
  tail += F(",\"used_count\":");
  tail += String(static_cast<unsigned int>(usedCount));
  tail += '}';
  server.sendContent(tail);
  server.sendContent("");

  Serial.print(F("Slots API streamed, used="));
  Serial.println(static_cast<unsigned int>(usedCount));
#endif
}

bool readSlotRequest(JsonDocument& doc, uint8_t& slot) {
  if (!server.hasArg("plain")) { sendJsonError(400, "Missing JSON request body"); return false; }
  if (deserializeJson(doc, server.arg("plain"))) { sendJsonError(400, "Invalid JSON request body"); return false; }
  const int requested = doc["slot"] | 0;
  if (requested < 1 || requested > OPENRF_SLOT_COUNT) { sendJsonError(400, "Slot must be between 1 and 30"); return false; }
  slot = static_cast<uint8_t>(requested);
  return true;
}

void handleSlotSaveApi() {
  JsonDocument doc; uint8_t slot;
  if (!readSlotRequest(doc, slot)) return;
  const LearnCaptureInfo capture = Radio.getLearnCaptureInfo();
  if (!capture.available || (capture.state != LearnState::PREVIEW_READY && capture.state != LearnState::ACCEPTED_RAM)) {
    sendJsonError(409, "No valid Learn preview is ready to save"); return;
  }
  String name = doc["name"].is<const char*>() ? doc["name"].as<String>() : ("RF Slot " + String(slot));
  name.trim();
  if (name.length() > OPENRF_SLOT_NAME_MAX) { sendJsonError(400, "Slot name is too long"); return; }
  const uint16_t count = Radio.copyLearnRaw(openrfScratch, OPENRF_MAX_RAW_PULSES);
  uint32_t fingerprint = 0;
  if (!rfFrequencySupported(capture.frequencyMHz)) {
    sendJsonError(400, "Learn capture frequency is outside the supported CC1101 bands"); return;
  }
  if (!storageSaveSlot(slot, name, capture.frequencyMHz, openrfScratch, count, capture.durationUs, &fingerprint)) {
    sendJsonError(500, "Failed to save slot to LittleFS"); return;
  }
  JsonDocument response;
  response["success"] = true;
  response["message"] = "Signal saved to slot " + String(slot);
  response["slot"] = slot;
  response["frequency_mhz"] = capture.frequencyMHz;
  response["fingerprint"] = fingerprint;
  String output; serializeJson(response, output); server.send(200, "application/json", output);
  // Saving a preview completes the temporary lab operation. Return to the
  // permanent 345 MHz receiver immediately instead of waiting for the timer.
  Radio.cancelTemporaryOperation();
  mqttPublishStatus();
  if (mqttIsConnected() && config.homeAssistantDiscovery) mqttPublishDiscovery();
  Serial.print("SLOT saved: "); Serial.print(slot); Serial.print(", "); Serial.print(count);
  Serial.print(" pulses, fingerprint "); Serial.println(fingerprint, HEX);
}

void handleSlotSendApi() {
  JsonDocument doc; uint8_t slot;
  if (!readSlotRequest(doc, slot)) return;
  SlotInfo info;
  if (!storageLoadSlot(slot, openrfScratch, OPENRF_MAX_RAW_PULSES, info)) { sendJsonError(404, "Slot is empty or invalid"); return; }
  if (!rfFrequencySupported(info.frequencyMHz)) {
    sendJsonError(400, "This slot uses an unsupported CC1101 frequency"); return;
  }
  bool sent = false;
  if (rfFrequencyKind(info.frequencyMHz) == RfFrequencyKind::Fan433) {
    FanCommand command;
    command.slot = slot;
    command.pulses = openrfScratch;
    command.pulseCount = info.pulseCount;
    command.repeats = config.replayCount;
    command.valid = true;
    sent = Radio.sendFanCommand(command);
  } else {
    sent = Radio.sendRawAtFrequency(openrfScratch, info.pulseCount,
                                    config.replayCount, info.frequencyMHz,
                                    "Saved RF slot");
  }
  if (!sent) { mqttPublishStatus(); sendJsonError(500, "RF transmission failed"); return; }
  sendSuccess("Slot " + String(slot) + " transmitted");
  mqttPublishStatus();
  Serial.print("SLOT sent: "); Serial.println(slot);
}

void handleSlotRenameApi() {
  JsonDocument doc; uint8_t slot;
  if (!readSlotRequest(doc, slot)) return;
  const char* rawName = doc["name"] | "";
  String name = rawName; name.trim();
  if (name.length() == 0 || name.length() > OPENRF_SLOT_NAME_MAX) { sendJsonError(400, "Name must contain 1 to 32 characters"); return; }
  if (!storageRenameSlot(slot, name)) { sendJsonError(404, "Slot is empty or rename failed"); return; }
  sendSuccess("Slot " + String(slot) + " renamed");
  if (mqttIsConnected() && config.homeAssistantDiscovery) mqttPublishDiscovery();
}

void handleSlotDeleteApi() {
  JsonDocument doc; uint8_t slot;
  if (!readSlotRequest(doc, slot)) return;
  if (!storageDeleteSlot(slot)) { sendJsonError(500, "Failed to delete slot"); return; }
  sendSuccess("Slot " + String(slot) + " deleted");
  if (mqttIsConnected() && config.homeAssistantDiscovery) mqttPublishDiscovery();
  Serial.print("SLOT deleted: "); Serial.println(slot);
}


void handleRxSlotsApi() {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  server.sendContent("{\"count\":10,\"used_count\":" + String(rxSlotCountUsed()) + ",\"learn_state\":\"" + String(rxSlotLearnState()) + "\",\"learning_slot\":" + String(rxSlotLearningId()) + ",\"slots\":[");
  for (uint8_t i=1;i<=OPENRF_RX_SLOT_COUNT;i++) {
    if (i>1) server.sendContent(",");
    RxSlotInfo x=rxSlotGetInfo(i); JsonDocument d;
    d["id"]=i; d["used"]=x.used; d["enabled"]=x.enabled; d["name"]=x.name;
    d["protocol"]=x.protocol; d["symbol_count"]=x.symbolCount;
    d["device_id"]=x.deviceId; d["command"]=x.command; d["code"]=x.code;
    d["match_code"]=x.matchCode; d["pulse_length_us"]=x.pulseLengthUs;
    d["match_count"]=x.matchCount; d["last_quality"]=x.lastQuality; d["last_rssi"]=x.lastRssi;
    d["channel"]=x.channel; d["event"]=x.event; d["contact_open"]=x.contactOpen;
    if (x.statusByteKnown) d["status_byte"] = x.statusByte;
    else d["status_byte"] = nullptr;
    d["reed_open"]=x.reedOpen; d["alarm"]=x.alarm; d["tamper"]=x.tamper;
    d["battery_low"]=x.batteryLow; d["heartbeat"]=x.heartbeat; d["last_seen_ms"]=x.lastSeenMs;
    d["contact_state"]=securityContactStateName(x.contactState);
    d["previous_contact_state"]=securityContactStateName(x.previousContactState);
    d["state_known"]=x.stateKnown; d["state_confirmed"]=x.stateKnown;
    d["state_transition"]=x.stateTransition;
    d["last_transition_ms"]=x.lastTransitionMs; d["transition_count"]=x.transitionCount;
    String out; serializeJson(d,out); server.sendContent(out); runtimeGuardFeed(); yield();
  }
  server.sendContent("]}");
}
void handleRxLearnApi() {
  JsonDocument body; if (deserializeJson(body, server.arg("plain"))) { sendJsonError(400,"Invalid JSON"); return; }
  uint8_t slot=body["slot"]|0; String defaultName = "RX Slot " + String(slot); const char* rawName = body["name"] | ""; String name = rawName[0] ? String(rawName) : defaultName;
  if (!rxSlotStartLearn(slot,name)) { sendJsonError(409,"RX learn is busy or unavailable"); return; }
  JsonDocument d; d["ok"]=true; d["message"]="Waiting for RF signal"; sendJsonDoc(200,d);
}
void handleRxVerifyApi() {
  JsonDocument body;
  if (deserializeJson(body, server.arg("plain"))) { sendJsonError(400,"Invalid JSON"); return; }
  const int requested = body["slot"] | 0;
  if (requested < 1 || requested > OPENRF_RX_SLOT_COUNT || !rxSlotStartVerify(static_cast<uint8_t>(requested))) {
    sendJsonError(409, "Sensor is unavailable for verification"); return;
  }
  JsonDocument d; d["ok"] = true; d["message"] = "Open or close this sensor once to verify its identity"; sendJsonDoc(200, d);
}
void handleRxDeleteApi(){ JsonDocument b;if(deserializeJson(b,server.arg("plain"))){sendJsonError(400,"Invalid JSON");return;} uint8_t slot=b["slot"]|0; bool ok=rxSlotDelete(slot); if(ok&&config.homeAssistantDiscovery)mqttPublishDiscovery(); JsonDocument d;d["ok"]=ok;d["message"]=ok?"RX slot deleted":"Delete failed";sendJsonDoc(ok?200:400,d);}
void handleRxRenameApi(){ JsonDocument b;if(deserializeJson(b,server.arg("plain"))){sendJsonError(400,"Invalid JSON");return;} uint8_t slot=b["slot"]|0;String name=b["name"]|"";bool ok=rxSlotRename(slot,name);if(ok&&config.homeAssistantDiscovery)mqttPublishDiscovery();JsonDocument d;d["ok"]=ok;d["message"]=ok?"RX slot renamed":"Rename failed";sendJsonDoc(ok?200:400,d);}
void handleRxEnableApi(){ JsonDocument b;if(deserializeJson(b,server.arg("plain"))){sendJsonError(400,"Invalid JSON");return;}uint8_t slot=b["slot"]|0;bool enabled=b["enabled"]|false;bool ok=rxSlotSetEnabled(slot,enabled);if(ok&&config.homeAssistantDiscovery)mqttPublishDiscovery();JsonDocument d;d["ok"]=ok;d["message"]=ok?(enabled?"RX slot enabled":"RX slot disabled"):"Update failed";sendJsonDoc(ok?200:400,d);}

void handleGetConfigApi() {
  server.send(200, "application/json", configToJson());
}

void handlePostConfigApi() {
  if (!server.hasArg("plain")) {
    sendJsonError(400, "Missing JSON request body");
    return;
  }

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, server.arg("plain"));

  if (error) {
    sendJsonError(400, "Invalid JSON request body");
    return;
  }

  if (!doc["hostname"].is<const char*>()) {
    sendJsonError(400, "Hostname is required");
    return;
  }

  String hostname = doc["hostname"].as<String>();
  hostname.trim();

  if (hostname.length() == 0 || hostname.length() > 32) {
    sendJsonError(400, "Hostname must contain 1 to 32 characters");
    return;
  }

  const char* rawWifiSsid = doc["wifi_ssid"] | "";
  String wifiSsid = rawWifiSsid;
  wifiSsid.trim();
  if (wifiSsid.length() > 32) {
    sendJsonError(400, "WiFi SSID must be 32 characters or fewer");
    return;
  }

  bool mqttEnabled = doc["mqtt_enabled"] | false;

  const char* rawMqttHost = doc["mqtt_host"] | "";
  String mqttHost = rawMqttHost;
  mqttHost.trim();

  uint32_t mqttPort = doc["mqtt_port"] | 1883;
  if (mqttPort < 1 || mqttPort > 65535) {
    sendJsonError(400, "MQTT port must be between 1 and 65535");
    return;
  }

  if (mqttEnabled && mqttHost.length() == 0) {
    sendJsonError(400, "MQTT host is required when MQTT is enabled");
    return;
  }

  const char* rawMqttUser = doc["mqtt_user"] | "";
  String mqttUser = rawMqttUser;
  mqttUser.trim();

  uint32_t replayCount = doc["replay_count"] | 1;
  if (replayCount < 1 || replayCount > 10) {
    sendJsonError(400, "Replay count must be between 1 and 10");
    return;
  }

  config.hostname = hostname;
  config.wifiSsid = wifiSsid;
  if (doc["wifi_password"].is<const char*>()) {
    String wifiPassword = doc["wifi_password"].as<String>();
    if (wifiPassword.length() > 0) config.wifiPassword = wifiPassword;
  }
  config.mqttEnabled = mqttEnabled;
  config.mqttHost = mqttHost;
  config.mqttPort = static_cast<uint16_t>(mqttPort);
  config.mqttUser = mqttUser;
  config.homeAssistantDiscovery = doc["home_assistant_discovery"] | true;
  config.replayCount = static_cast<uint8_t>(replayCount);

  // Empty password means: keep the currently saved password.
  if (doc["mqtt_password"].is<const char*>()) {
    String mqttPassword = doc["mqtt_password"].as<String>();
    if (mqttPassword.length() > 0) {
      config.mqttPassword = mqttPassword;
    }
  }

  if (!configSave()) {
    sendJsonError(500, "Failed to save configuration to LittleFS");
    return;
  }

  JsonDocument response;
  response["success"] = true;
  response["message"] = "Configuration saved. OpenRF Platform is restarting and will join the configured WiFi network.";
  response["restart_required"] = true;

  String output;
  serializeJson(response, output);
  server.sendHeader("Connection", "close");
  server.send(200, "application/json", output);
  mqttPublishStatus();
  scheduleRestart(3000, F("configuration save"));
}


void scheduleRestart(uint32_t delayMs, const __FlashStringHelper* reason) {
  restartScheduled = true;
  restartAtMs = millis() + delayMs;
  Serial.print(F("Restart scheduled: "));
  Serial.println(reason);
}

void handleBackupDownload() {
  uint16_t fileCount = 0;
  const size_t contentLength = backupCalculateSize(fileCount);
  if (fileCount == 0 || contentLength == 0) {
    sendJsonError(500, "Nothing is available to back up");
    return;
  }

  String filename = "OpenRF-Platform-backup-" + String(millis()) + ".orfbackup";
  server.sendHeader("Content-Disposition", "attachment; filename=\"" + filename + "\"");
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Connection", "close");
  server.setContentLength(contentLength);
  server.send(200, "application/octet-stream", "");

  String error;
  WiFiClient client = server.client();
  if (!backupStreamToClient(client, error)) {
    Serial.print(F("Backup stream failed: "));
    Serial.println(error);
  } else {
    Serial.print(F("Backup downloaded, files="));
    Serial.println(fileCount);
  }
}

void handleBackupUpload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    backupUploadOk = false;
    backupUploadRejected = false;
    backupUploadLimit = 0;
    backupUploadMessage = "Backup upload started";
    if (LittleFS.exists(BACKUP_UPLOAD_PATH)) LittleFS.remove(BACKUP_UPLOAD_PATH);
    backupUploadLimit = littleFsTotalBytes();
    if (backupUploadLimit == 0) {
      backupUploadRejected = true;
      backupUploadMessage = "Backup upload rejected: LittleFS capacity is unavailable";
      return;
    }
    backupUploadFile = LittleFS.open(BACKUP_UPLOAD_PATH, "w");
    if (!backupUploadFile) {
      backupUploadRejected = true;
      backupUploadMessage = "Could not create temporary backup file";
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (backupUploadRejected) return;
    if (!uploadChunkFits(upload, backupUploadLimit)) {
      backupUploadRejected = true;
      backupUploadMessage = "Backup upload exceeds the LittleFS capacity limit";
      if (backupUploadFile) backupUploadFile.close();
      LittleFS.remove(BACKUP_UPLOAD_PATH);
      return;
    }
    if (backupUploadFile && backupUploadFile.write(upload.buf, upload.currentSize) != upload.currentSize) {
      backupUploadRejected = true;
      backupUploadMessage = "Could not write uploaded backup";
      backupUploadFile.close();
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (backupUploadFile) backupUploadFile.close();
    if (backupUploadRejected) {
      LittleFS.remove(BACKUP_UPLOAD_PATH);
      return;
    }
    String error;
    backupUploadOk = backupRestoreFromFile(BACKUP_UPLOAD_PATH, error);
    backupUploadMessage = backupUploadOk ? "Backup restored successfully" : error;
    LittleFS.remove(BACKUP_UPLOAD_PATH);
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (backupUploadFile) backupUploadFile.close();
    LittleFS.remove(BACKUP_UPLOAD_PATH);
    backupUploadMessage = "Backup upload was aborted";
  }
}

void handleBackupRestoreComplete() {
  JsonDocument doc;
  doc["success"] = backupUploadOk;
  doc["message"] = backupUploadMessage;
  doc["restart_required"] = backupUploadOk;
  String output;
  serializeJson(doc, output);
  server.send(backupUploadOk ? 200 : 400, "application/json", output);
  if (backupUploadOk) scheduleRestart(2500, F("backup restore"));
}

void handleOtaUpload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    otaUploadOk = false;
    otaUploadRejected = false;
    otaUpdateStarted = false;
    otaUploadMessage = "Firmware upload started";
    Radio.stopReceive();
    const uint32_t freeSketchSpace = ESP.getFreeSketchSpace();
    const uint32_t maxSketchSpace = freeSketchSpace > 0x1000
                                        ? (freeSketchSpace - 0x1000) & 0xFFFFF000
                                        : 0;
    otaUploadLimit = maxSketchSpace;
    if (maxSketchSpace == 0 || !Update.begin(maxSketchSpace, U_FLASH)) {
      otaUploadRejected = true;
#ifdef ESP32
      otaUploadMessage = Update.errorString();
#else
      otaUploadMessage = Update.getErrorString();
#endif
      Update.printError(Serial);
    } else {
      otaUpdateStarted = true;
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (otaUploadRejected || !otaUpdateStarted) return;
    if (!uploadChunkFits(upload, otaUploadLimit)) {
      otaUploadRejected = true;
      otaUploadMessage = "Firmware upload exceeds the inactive app partition";
      Update.end(false);
      otaUpdateStarted = false;
      Radio.startReceive();
      return;
    }
    // A LittleFS/flash write can briefly exceed the normal loop-watchdog
    // interval on either MCU. Suspend only around this bounded chunk, then
    // resume immediately so a stalled request cannot disable recovery for the
    // whole web server.
    runtimeGuardSuspend();
    const size_t written = Update.hasError() ? 0 : Update.write(upload.buf, upload.currentSize);
    runtimeGuardResume();
    if (!Update.hasError() && written != upload.currentSize) {
#ifdef ESP32
      otaUploadMessage = Update.errorString();
#else
      otaUploadMessage = Update.getErrorString();
#endif
      Update.printError(Serial);
    }
    yield();
  } else if (upload.status == UPLOAD_FILE_END) {
    if (otaUploadRejected || !otaUpdateStarted) {
      if (otaUpdateStarted) Update.end(false);
      otaUpdateStarted = false;
      runtimeGuardResume();
      Radio.startReceive();
      return;
    }
    runtimeGuardSuspend();
    const bool updateOk = !Update.hasError() && Update.end(true);
    runtimeGuardResume();
    otaUpdateStarted = false;
    if (updateOk) {
      otaUploadOk = true;
      otaUploadMessage = "Firmware installed successfully. Restarting...";
    } else {
#ifdef ESP32
      otaUploadMessage = Update.errorString();
#else
      otaUploadMessage = Update.getErrorString();
#endif
      Update.printError(Serial);
      Radio.startReceive();
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (otaUpdateStarted) Update.end(false);
    otaUpdateStarted = false;
    otaUploadRejected = true;
    otaUploadMessage = "Firmware upload was aborted";
    runtimeGuardResume();
    Radio.startReceive();
  }
}

void handleOtaComplete() {
  JsonDocument doc;
  doc["success"] = otaUploadOk;
  doc["message"] = otaUploadMessage;
  doc["restart_required"] = otaUploadOk;
  String output;
  serializeJson(doc, output);
  server.sendHeader("Connection", "close");
  server.send(otaUploadOk ? 200 : 400, "application/json", output);
  if (otaUploadOk) scheduleRestart(2000, F("firmware update"));
}

void handleUploadFs() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    fsUploadOk = false;
    fsUploadRejected = false;
    fsUpdateStarted = false;
    fsUploadLimit = littleFsTotalBytes();
    fsUploadAuthorized = server.hasArg("confirm") &&
                         server.arg("confirm") == "replace-config";
    if (!fsUploadAuthorized) {
      fsUploadRejected = true;
      fsUploadMessage =
          "Rejected: filesystem replacement requires ?confirm=replace-config "
          "after a private backup and recovery path are ready";
      return;
    }
    fsUploadMessage = "LittleFS image upload started; saved configuration will be replaced";
    Serial.printf("LittleFS upload: %s (%u bytes)\n", upload.filename.c_str(), upload.totalSize);
    if (fsUploadLimit == 0) {
      fsUploadRejected = true;
      fsUploadMessage = "LittleFS capacity is unavailable";
      return;
    }
#ifdef ESP32
    const bool fsBeginOk = Update.begin(fsUploadLimit, U_SPIFFS);
    if (!fsBeginOk) {
      fsUploadMessage = Update.errorString();
      Update.printError(Serial);
    }
#else
    const bool fsBeginOk = Update.begin(fsUploadLimit, U_FS);
    if (!fsBeginOk) {
      fsUploadMessage = Update.getErrorString();
      Update.printError(Serial);
    }
#endif
    if (fsBeginOk) fsUpdateStarted = true;
    if (!fsUpdateStarted) fsUploadRejected = true;
  } else if (upload.status == UPLOAD_FILE_WRITE && fsUploadAuthorized) {
    if (fsUploadRejected || !fsUpdateStarted) return;
    if (!uploadChunkFits(upload, fsUploadLimit)) {
      fsUploadRejected = true;
      fsUploadMessage = "LittleFS image exceeds the filesystem partition";
      Update.end(false);
      fsUpdateStarted = false;
      return;
    }
    runtimeGuardSuspend();
    const size_t written = Update.hasError() ? 0 : Update.write(upload.buf, upload.currentSize);
    runtimeGuardResume();
    if (!Update.hasError() && written != upload.currentSize) {
#ifdef ESP32
      fsUploadMessage = Update.errorString();
#else
      fsUploadMessage = Update.getErrorString();
#endif
      Update.printError(Serial);
    }
  } else if (upload.status == UPLOAD_FILE_END && fsUploadAuthorized) {
    if (fsUploadRejected || !fsUpdateStarted) {
      if (fsUpdateStarted) Update.end(false);
      fsUpdateStarted = false;
      fsUploadAuthorized = false;
      return;
    }
    runtimeGuardSuspend();
    const bool updateOk = !Update.hasError() && Update.end(true);
    runtimeGuardResume();
    fsUpdateStarted = false;
    if (updateOk) {
      fsUploadOk = true;
      fsUploadMessage = "LittleFS image installed. Restarting to mount new filesystem...";
      Serial.println(F("LittleFS upload complete, restarting"));
    } else {
#ifdef ESP32
      fsUploadMessage = Update.errorString();
#else
      fsUploadMessage = Update.getErrorString();
#endif
      Update.printError(Serial);
    }
    fsUploadAuthorized = false;
  } else if (upload.status == UPLOAD_FILE_ABORTED && fsUploadAuthorized) {
    if (fsUpdateStarted) Update.end(false);
    fsUpdateStarted = false;
    fsUploadRejected = true;
    fsUploadMessage = "LittleFS upload was aborted";
    fsUploadAuthorized = false;
  }
}

void handleUploadFsComplete() {
  JsonDocument doc;
  doc["success"] = fsUploadOk;
  doc["message"] = fsUploadMessage;
  doc["restart_required"] = fsUploadOk;
  String output;
  serializeJson(doc, output);
  server.sendHeader("Connection", "close");
  server.send(fsUploadOk ? 200 : 400, "application/json", output);
  if (fsUploadOk) scheduleRestart(2000, F("LittleFS upload"));
}

bool isAllowedUiPath(const String& path) {
  return path == "/index.html" || path == "/app.js" ||
         path == "/style.css" || path == "/logo.svg";
}

void handleUiUpload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    uiUploadOk = false;
    uiUploadRejected = false;
    uiUploadLimit = MAX_UI_UPLOAD_BYTES;
    uiUploadMessage = "UI upload started";
    uiUploadPath = server.arg("path");
    if (!isAllowedUiPath(uiUploadPath)) {
      uiUploadRejected = true;
      uiUploadMessage = "UI path is not allowed";
      return;
    }
    if (LittleFS.exists(UI_UPLOAD_TEMP_PATH)) LittleFS.remove(UI_UPLOAD_TEMP_PATH);
    uiUploadFile = LittleFS.open(UI_UPLOAD_TEMP_PATH, "w");
    if (!uiUploadFile) {
      uiUploadRejected = true;
      uiUploadMessage = "Could not create temporary UI file";
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (uiUploadRejected) return;
    if (!uploadChunkFits(upload, uiUploadLimit)) {
      uiUploadRejected = true;
      uiUploadMessage = "UI file exceeds the 64 KiB limit";
      if (uiUploadFile) uiUploadFile.close();
      LittleFS.remove(UI_UPLOAD_TEMP_PATH);
      return;
    }
    runtimeGuardSuspend();
    const size_t written = uiUploadFile ? uiUploadFile.write(upload.buf, upload.currentSize) : 0;
    runtimeGuardResume();
    if (uiUploadFile && written != upload.currentSize) {
      uiUploadRejected = true;
      uiUploadMessage = "Could not write uploaded UI file";
      uiUploadFile.close();
    }
    runtimeGuardFeed();
    yield();
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uiUploadFile) uiUploadFile.close();
    if (uiUploadRejected || !isAllowedUiPath(uiUploadPath) || !LittleFS.exists(UI_UPLOAD_TEMP_PATH)) {
      uiUploadMessage = "UI upload was rejected";
      LittleFS.remove(UI_UPLOAD_TEMP_PATH);
      return;
    }
    LittleFS.remove(uiUploadPath);
    uiUploadOk = LittleFS.rename(UI_UPLOAD_TEMP_PATH, uiUploadPath);
    uiUploadMessage = uiUploadOk ? "UI file installed" : "Could not install UI file";
    runtimeGuardFeed();
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (uiUploadFile) uiUploadFile.close();
    LittleFS.remove(UI_UPLOAD_TEMP_PATH);
    uiUploadMessage = "UI upload was aborted";
    runtimeGuardFeed();
  }
}

void handleUiUploadComplete() {
  JsonDocument doc;
  doc["success"] = uiUploadOk;
  doc["message"] = uiUploadMessage;
  doc["path"] = uiUploadPath;
  String output;
  serializeJson(doc, output);
  server.send(uiUploadOk ? 200 : 400, "application/json", output);
}

void handleUiRawUpload() {
  const String path = server.arg("path");
  if (!isAllowedUiPath(path) || !server.hasArg("plain")) {
    sendJsonError(400, "Provide an allowed path and raw file body");
    return;
  }
  const String body = server.arg("plain");
  if (body.isEmpty()) {
    sendJsonError(400, "UI file body must not be empty");
    return;
  }
  if (body.length() > MAX_UI_UPLOAD_BYTES) {
    sendJsonError(413, "UI file body exceeds the 64 KiB limit");
    return;
  }
  File file = LittleFS.open(path, "w");
  if (!file) {
    sendJsonError(500, "Could not open UI file");
    return;
  }
  const size_t written = file.write(reinterpret_cast<const uint8_t*>(body.c_str()), body.length());
  file.close();
  if (written != body.length()) {
    sendJsonError(500, "Could not write complete UI file");
    return;
  }
  JsonDocument doc;
  doc["success"] = true;
  doc["message"] = "UI file installed";
  doc["path"] = path;
  doc["bytes"] = written;
  sendJsonDoc(200, doc);
}

void handleFanSendApi() {
  if (!server.hasArg("plain")) {
    sendJsonError(400, "Missing JSON request body");
    return;
  }

  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) {
    sendJsonError(400, "Invalid JSON");
    return;
  }

  const int slot = doc["slot"] | 0;
  if (slot < 1 || slot > OPENRF_SLOT_COUNT) {
    sendJsonError(400, "Invalid slot");
    return;
  }

  SlotInfo info;
  if (!storageLoadSlot(static_cast<uint8_t>(slot), openrfScratch, OPENRF_MAX_RAW_PULSES, info)) {
    sendJsonError(404, "Slot is empty");
    return;
  }
  if (rfFrequencyKind(info.frequencyMHz) != RfFrequencyKind::Fan433) {
    sendJsonError(400, "This slot is not a 433.92 MHz fan/appliance signal");
    return;
  }

  FanCommand cmd;
  cmd.slot = static_cast<uint8_t>(slot);
  cmd.pulses = openrfScratch;
  cmd.pulseCount = info.pulseCount;
  cmd.repeats = config.replayCount;
  cmd.valid = true;

  const bool sent = Radio.sendFanCommand(cmd);
  const FanCommandResult result = Radio.getStatus().lastFanResult;

  JsonDocument response;
  response["success"] = sent;
  response["message"] = result.message;
  response["two_gig_unavailable_ms"] = result.twoGigUnavailableMs;
  if (!sent) response["error"] = result.message;

  String output;
  serializeJson(response, output);
  server.send(sent ? 200 : 500, "application/json", output);
  mqttPublishStatus();

  Serial.print("FAN send: slot="); Serial.print(slot);
  Serial.print(", success="); Serial.print(sent ? "yes" : "no");
  Serial.print(", 2GIG down "); Serial.print(result.twoGigUnavailableMs);
  Serial.println(" ms");
}

void handleFanLearnStartApi() {
  if (rxSlotLearningId() != 0) {
    sendJsonError(409, "Finish 2GIG sensor enrollment before starting a fan capture");
    return;
  }
  if (!server.hasArg("plain")) {
    sendJsonError(400, "Missing JSON request body");
    return;
  }

  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) {
    sendJsonError(400, "Invalid JSON");
    return;
  }

  const uint32_t requestedDurationSeconds = doc["duration_seconds"] | 30;
  const uint32_t durationSeconds = constrain(requestedDurationSeconds, 1UL, 60UL);
  const uint32_t durationMs = durationSeconds * 1000UL;

  if (!Radio.beginFanCapture(durationMs)) {
    sendJsonError(409, "Radio is busy or fan capture failed to start");
    return;
  }

  JsonDocument response;
  response["success"] = true;
  response["message"] = "Fan capture started. 2GIG monitoring temporarily paused.";
  response["duration_seconds"] = durationSeconds;
  response["warning"] = "2GIG security sensor monitoring is PAUSED during fan learning";

  String output;
  serializeJson(response, output);
  server.send(200, "application/json", output);
  mqttPublishStatus();

  Serial.print("FAN capture started: ");
  Serial.print(durationSeconds);
  Serial.println(" seconds");
}

void handleFanLearnCancelApi() {
  const bool ok = Radio.cancelFanCapture();

  JsonDocument doc;
  doc["success"] = ok;
  doc["message"] = ok ? "Fan capture cancelled. 2GIG receiver restored."
                      : "No active fan capture to cancel";

  String output;
  serializeJson(doc, output);
  server.send(ok ? 200 : 404, "application/json", output);
  mqttPublishStatus();
}

void handleNotFound() {
  if (server.uri().startsWith("/api/")) {
    sendJsonError(404, "API endpoint not found");
    return;
  }

  server.send(404, "text/plain", "Not found");
}

}  // namespace

void webBegin() {
  // Arduino WebServer's three-argument overload copies an uninitialized global
  // upload callback. Pass an explicit empty callback to every ordinary route.
  // ponytail: one framework-quirk workaround; remove when the dependency initializes it.
  const OpenRfHandler noUpload;

  server.on("/", HTTP_GET, authenticatedHandler(handleRoot), noUpload);

  server.on("/style.css", HTTP_GET, authenticatedHandler([]() {
    serveFile("/style.css", "text/css");
  }), noUpload);

  server.on("/app.js", HTTP_GET, authenticatedHandler([]() {
    serveFile("/app.js", "application/javascript");
  }), noUpload);

  server.on("/logo.svg", HTTP_GET, authenticatedHandler([]() {
    serveFile("/logo.svg", "image/svg+xml");
  }), noUpload);

  server.on("/api/status", HTTP_GET, authenticatedHandler(handleStatusApi), noUpload);
  server.on("/api/radio", HTTP_GET, authenticatedHandler(handleRadioApi), noUpload);
  server.on("/api/radio/raw", HTTP_GET, authenticatedHandler(handleRadioRawApi), noUpload);
  server.on("/api/radio/learn", HTTP_GET, authenticatedHandler(handleLearnStatusApi), noUpload);
  server.on("/api/radio/learn/raw", HTTP_GET, authenticatedHandler(handleLearnRawApi), noUpload);
  server.on("/api/radio/learn/start", HTTP_POST, authenticatedHandler(handleLearnStartApi), noUpload);
  server.on("/api/radio/learn/accept", HTTP_POST, authenticatedHandler(handleLearnAcceptApi), noUpload);
  server.on("/api/radio/learn/discard", HTTP_POST, authenticatedHandler(handleLearnDiscardApi), noUpload);
  server.on("/api/radio/learn/test-send", HTTP_POST, authenticatedHandler(handleLearnTestSendApi), noUpload);
  server.on("/api/rf/profiles", HTTP_GET, authenticatedHandler(handleRfProfilesApi), noUpload);
  server.on("/api/rf/capture", HTTP_GET, authenticatedHandler(handleRfCaptureStatusApi), noUpload);
  server.on("/api/rf/capture/start", HTTP_POST, authenticatedHandler(handleRfCaptureStartApi), noUpload);
  server.on("/api/rf/capture/cancel", HTTP_POST, authenticatedHandler(handleRfCaptureCancelApi), noUpload);
  server.on("/api/rf/scan", HTTP_GET, authenticatedHandler(handleRfScanStatusApi), noUpload);
  server.on("/api/rf/scan/start", HTTP_POST, authenticatedHandler(handleRfScanStartApi), noUpload);
  server.on("/api/rf/scan/cancel", HTTP_POST, authenticatedHandler(handleRfScanCancelApi), noUpload);
  server.on("/api/fan/send", HTTP_POST, authenticatedHandler(handleFanSendApi), noUpload);
  server.on("/api/fan/learn/start", HTTP_POST, authenticatedHandler(handleFanLearnStartApi), noUpload);
  server.on("/api/fan/learn/cancel", HTTP_POST, authenticatedHandler(handleFanLearnCancelApi), noUpload);
  server.on("/api/debug/radio", HTTP_GET, authenticatedHandler(handleRadioDebugApi), noUpload);
  server.on("/api/debug/radio/reset", HTTP_POST, authenticatedHandler(handleRadioDebugResetApi), noUpload);
  server.on("/api/analyzer", HTTP_GET, authenticatedHandler(handleAnalyzerApi), noUpload);
  server.on("/api/slots", HTTP_GET, authenticatedHandler(handleSlotsApi), noUpload);
  server.on("/api/slots/save", HTTP_POST, authenticatedHandler(handleSlotSaveApi), noUpload);
  server.on("/api/slots/send", HTTP_POST, authenticatedHandler(handleSlotSendApi), noUpload);
  server.on("/api/slots/rename", HTTP_POST, authenticatedHandler(handleSlotRenameApi), noUpload);
  server.on("/api/slots/delete", HTTP_POST, authenticatedHandler(handleSlotDeleteApi), noUpload);
  server.on("/api/rxslots", HTTP_GET, authenticatedHandler(handleRxSlotsApi), noUpload);
  server.on("/api/rxslots/learn", HTTP_POST, authenticatedHandler(handleRxLearnApi), noUpload);
  server.on("/api/rxslots/verify", HTTP_POST, authenticatedHandler(handleRxVerifyApi), noUpload);
  server.on("/api/rxslots/delete", HTTP_POST, authenticatedHandler(handleRxDeleteApi), noUpload);
  server.on("/api/rxslots/rename", HTTP_POST, authenticatedHandler(handleRxRenameApi), noUpload);
  server.on("/api/rxslots/enable", HTTP_POST, authenticatedHandler(handleRxEnableApi), noUpload);
  server.on("/api/config", HTTP_GET, authenticatedHandler(handleGetConfigApi), noUpload);
  server.on("/api/config", HTTP_POST, authenticatedHandler(handlePostConfigApi), noUpload);
  server.on("/api/system/backup", HTTP_GET, authenticatedHandler(handleBackupDownload), noUpload);
  server.on("/api/system/restore", HTTP_POST, authenticatedHandler(handleBackupRestoreComplete), authenticatedUploadHandler(handleBackupUpload));
  server.on("/api/system/ota", HTTP_POST, authenticatedHandler(handleOtaComplete), authenticatedUploadHandler(handleOtaUpload));
  server.on("/api/system/uploadfs", HTTP_POST, authenticatedHandler(handleUploadFsComplete), authenticatedUploadHandler(handleUploadFs));
  server.on("/api/system/ui", HTTP_POST, authenticatedHandler(handleUiUploadComplete), authenticatedUploadHandler(handleUiUpload));
  server.on("/api/system/ui-raw", HTTP_POST, authenticatedHandler(handleUiRawUpload), noUpload);

  server.onNotFound(authenticatedHandler(handleNotFound));
  server.begin();

  Serial.println("Web server started");
}

void webLoop() {
  server.handleClient();
  if (restartScheduled && static_cast<int32_t>(millis() - restartAtMs) >= 0) {
    restartScheduled = false;
    Serial.println("Restarting after configuration save");
    delay(50);
    ESP.restart();
  }
}
