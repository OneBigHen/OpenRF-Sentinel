#include <Arduino.h>
#include <ArduinoJson.h>
#ifdef ESP32
  #include <WiFi.h>
#else
  #include <ESP8266WiFi.h>
#endif
#include <PubSubClient.h>

#include "config.h"
#include "hardware.h"
#include "mqtt.h"
#include "radio.h"
#include "rf_policy.h"
#include "rxslots.h"
#include "storage.h"
#include "scratch.h"
#include "version.h"
#include "wifi.h"
#include "web.h"
#include "runtime_guard.h"
#include "scan.h"
#include "two_gig_event.h"

void publishScanStatusInternal(bool force = false);
void publishRxSlotBootStates();

namespace {
WiFiClient networkClient;
PubSubClient client(networkClient);
uint32_t lastConnectAttemptMs = 0;
uint32_t lastPublishedSequence = 0;
uint32_t lastStatusPublishMs = 0;
uint32_t lastScanStatePublishMs = 0;
uint32_t scanPublishSequence = 0;
uint8_t scanPublishResultIndex = OPENRF_MAX_SCAN_FREQUENCIES;
String baseTopic;
String clientId;
bool discoveryPending = false;
bool discoveryServicing = false;
bool discoveryWebServiceAllowed = false;

void serviceDiscoveryLoop();
bool publishGuarded(const String& topic, const char* payload, bool retained);

uint8_t pendingLearnSlot = 0;
String pendingLearnName;
bool pendingLearnActive = false;

void publishLearnState(const char* state, uint8_t slot = 0) {
  if (!client.connected()) return;
  JsonDocument doc;
  doc["state"] = state;
  if (slot > 0) doc["slot"] = slot;
  String payload;
  serializeJson(doc, payload);
  const String topic = baseTopic + "/learn/state";
  publishGuarded(topic, payload.c_str(), true);
}

uint8_t findFirstEmptySlot() {
  for (uint8_t slot = 1; slot <= OPENRF_SLOT_COUNT; slot++) {
    if (!storageSlotExists(slot)) return slot;
  }
  return 0;
}

bool beginMqttLearn(uint8_t slot, const String& name) {
  if (slot < 1 || slot > OPENRF_SLOT_COUNT || pendingLearnActive) return false;
  if (!Radio.startLearning()) return false;
  pendingLearnSlot = slot;
  pendingLearnName = name.length() ? name : ("RF Slot " + String(slot));
  pendingLearnActive = true;
  publishLearnState("waiting_for_signal", slot);
  Serial.print("MQTT learn started for slot ");
  Serial.println(slot);
  return true;
}

String sanitizeTopicPart(String value) {
  value.toLowerCase();
  String out;
  out.reserve(value.length());
  for (size_t i = 0; i < value.length(); i++) {
    const char c = value[i];
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') out += c;
    else if (c == ' ' || c == '.') out += '-';
  }
  if (out.length() == 0) out = "openrf-platform";
  return out;
}

String securityDeviceKey(uint8_t slot, const RxSlotInfo& info) {
  String identity = info.deviceId.length() ? info.deviceId : ("slot-" + String(slot));
  if (info.protocol.equalsIgnoreCase("2GIG") &&
      info.channel != 0 && info.channel != TWO_GIG_UNKNOWN_CHANNEL) {
    identity = String(info.channel, HEX) + "-" + identity;
  }
  return sanitizeTopicPart(identity);
}

String deviceIdentifier() {
#ifdef ESP32
  uint64_t mac = ESP.getEfuseMac();
  return "openrf_" + String((uint32_t)(mac & 0xFFFFFFFF), HEX);
#else
  return "openrf_" + String(ESP.getChipId(), HEX);
#endif
}

void addDevice(JsonDocument& doc) {
  JsonObject device = doc["device"].to<JsonObject>();
  JsonArray identifiers = device["identifiers"].to<JsonArray>();
  identifiers.add(deviceIdentifier());
  device["name"] = config.hostname;
  device["manufacturer"] = "OpenRF";
#ifdef ESP32
  device["model"] = "ESP32 CC1101 RF Platform";
#else
  device["model"] = "ESP8266 CC1101 RF Platform";
#endif
  device["sw_version"] = FW_VERSION;
  device["configuration_url"] = "http://" + WiFi.localIP().toString() + "/";
}

void addSecuritySensorDevice(JsonDocument& doc, uint8_t slot, const RxSlotInfo& info) {
  JsonObject device = doc["device"].to<JsonObject>();
  JsonArray identifiers = device["identifiers"].to<JsonArray>();
  identifiers.add(deviceIdentifier() + "_rx_" + String(slot));
  device["name"] = info.name;
  device["manufacturer"] = "OpenRF";
  device["model"] = "2GIG 345 MHz Security Sensor";
  device["via_device"] = deviceIdentifier();
  device["configuration_url"] = "http://" + WiFi.localIP().toString() + "/";
}

bool publishDiscoveryDocument(const String& topic, JsonDocument& doc) {
  String payload;
  payload.reserve(900);
  serializeJson(doc, payload);
  const bool ok = publishGuarded(topic, payload.c_str(), true);
  yield();
  serviceDiscoveryLoop();
  return ok;
}

void serviceDiscoveryLoop() {
  runtimeGuardFeed();
  yield();
  if (discoveryWebServiceAllowed && !discoveryServicing) {
    discoveryServicing = true;
    webLoop();
    discoveryServicing = false;
  }
  runtimeGuardFeed();
}

// PubSubClient writes through the ESP32 Wi-Fi client, whose retry path can
// outlive one Arduino loop pass when the broker or AP is unhealthy. Keep each
// publish inside the cooperative runtime-guard path so normal MQTT activity
// cannot starve the door receiver.
bool publishGuarded(const String& topic, const char* payload, bool retained) {
  if (!client.connected()) return false;
  // PubSubClient publishes synchronously. On ESP32, a connected-but-stalled
  // socket can spend longer than the loop-task watchdog inside the Wi-Fi
  // client's retry path even though the socket timeout is bounded. The radio
  // capture ISR continues during this syscall; suspend only the loop-task
  // watchdog for the bounded network operation, then re-arm it immediately.
  runtimeGuardSuspend();
  runtimeGuardFeed();
  const bool ok = client.publish(topic.c_str(), payload ? payload : "", retained);
  runtimeGuardResume();
  runtimeGuardFeed();
  yield();
  return ok;
}

bool sendSlot(uint8_t slot) {
  SlotInfo info;
  if (!storageLoadSlot(slot, openrfScratch, OPENRF_MAX_RAW_PULSES, info)) return false;

  if (!rfFrequencySupported(info.frequencyMHz)) {
    Serial.print("MQTT slot uses unsupported frequency: ");
    Serial.println(info.frequencyMHz, 3);
    return false;
  }

  // MQTT buttons are the Home Assistant-facing path for saved slots. Every
  // frequency takes the same bounded profile switch and verified 345 MHz
  // restoration path; fan behavior is retained only for its richer result.
  if (rfFrequencyKind(info.frequencyMHz) == RfFrequencyKind::Fan433) {
    FanCommand command;
    command.slot = slot;
    command.pulses = openrfScratch;
    command.pulseCount = info.pulseCount;
    command.repeats = config.replayCount;
    command.valid = true;
    return Radio.sendFanCommand(command);
  }

  return Radio.sendRawAtFrequency(openrfScratch, info.pulseCount,
                                  config.replayCount, info.frequencyMHz,
                                  "Saved RF slot");
}

void callback(char* topic, byte* payload, unsigned int length) {
  const String incoming(topic);

  if (incoming == baseTopic + "/learn/next") {
    const uint8_t slot = findFirstEmptySlot();
    if (slot == 0) {
      publishLearnState("no_empty_slot");
      return;
    }
    if (!beginMqttLearn(slot, "RF Slot " + String(slot))) {
      publishLearnState("busy", slot);
    }
    return;
  }

  if (incoming == baseTopic + "/scan/start") {
    ScanPlan plan = defaultScanPlan();
    String label = "Passive discovery scan";
    if (length > 0) {
      String request;
      request.reserve(length + 1);
      for (unsigned int i = 0; i < length; ++i) request += static_cast<char>(payload[i]);
      JsonDocument body;
      if (deserializeJson(body, request)) {
        publishGuarded(baseTopic + "/scan/error", "invalid_json", true);
        return;
      }
      if (body["label"].is<const char*>()) label = body["label"].as<String>();
      label.trim();
      if (label.length() == 0) label = "Passive discovery scan";
      if (label.length() > 32) label = label.substring(0, 32);
      if (body["dwell_seconds"].is<float>() || body["dwell_seconds"].is<int>()) {
        plan.dwellMs = static_cast<uint32_t>(body["dwell_seconds"].as<float>() * 1000.0F);
      } else if (body["dwell_ms"].is<uint32_t>()) {
        plan.dwellMs = body["dwell_ms"].as<uint32_t>();
      }
      plan.permitHomeProfile = body["permit_home_profile"] | false;
      JsonVariant requested = body["frequencies_mhz"];
      if (!requested.isNull() && requested.is<JsonArray>()) {
        uint8_t requestedCount = 0;
        for (JsonVariant value : requested.as<JsonArray>()) {
          if (requestedCount < OPENRF_MAX_SCAN_FREQUENCIES) {
            plan.frequenciesMHz[requestedCount] = value.as<float>();
          }
          requestedCount++;
        }
        plan.count = requestedCount;
      }
    }
    if (!scanStart(plan, label.c_str())) {
      publishGuarded(baseTopic + "/scan/error", scanLastError(), true);
    }
    publishScanStatusInternal(true);
    mqttPublishStatus();
    return;
  }

  if (incoming == baseTopic + "/scan/cancel") {
    if (!scanCancel()) {
      publishGuarded(baseTopic + "/scan/error", scanLastError(), true);
    }
    publishScanStatusInternal(true);
    mqttPublishStatus();
    return;
  }

  const String prefix = baseTopic + "/slot/";
  if (!incoming.startsWith(prefix)) return;

  const int slash = incoming.indexOf('/', prefix.length());
  if (slash < 0) return;
  const int slotNumber = incoming.substring(prefix.length(), slash).toInt();
  if (slotNumber < 1 || slotNumber > OPENRF_SLOT_COUNT) return;
  const uint8_t slot = static_cast<uint8_t>(slotNumber);
  const String action = incoming.substring(slash + 1);
  const String stateTopic = baseTopic + "/slot/" + String(slot) + "/state";

  if (action == "send") {
    const bool ok = sendSlot(slot);
    publishGuarded(stateTopic, ok ? "sent" : "error", true);
    // Publish after the operation so consumers can observe that a fan
    // command has returned the radio to its permanent 2GIG monitoring state.
    mqttPublishStatus();
    Serial.print("MQTT slot command: ");
    Serial.print(slot);
    Serial.println(ok ? " sent" : " failed");
    return;
  }

  if (action == "relearn") {
    const SlotInfo info = storageGetSlotInfo(slot);
    if (!info.used) {
      publishGuarded(stateTopic, "empty", true);
      return;
    }
    if (!beginMqttLearn(slot, info.name)) {
      publishGuarded(stateTopic, "learn_busy", true);
    } else {
      publishGuarded(stateTopic, "waiting_for_signal", true);
    }
    return;
  }

  if (action == "delete") {
    const bool ok = storageDeleteSlot(slot);
    publishGuarded(stateTopic, ok ? "deleted" : "error", true);
    if (ok && config.homeAssistantDiscovery) mqttPublishDiscovery();
    mqttPublishStatus();
    Serial.print("MQTT slot delete: ");
    Serial.print(slot);
    Serial.println(ok ? " deleted" : " failed");
  }
}

void connectIfNeeded() {
  if (!config.mqttEnabled || client.connected() || !wifiStationConnected()) return;
  if (millis() - lastConnectAttemptMs < 5000) return;
  lastConnectAttemptMs = millis();

  const String availability = baseTopic + "/availability";
  bool connected;
  if (config.mqttUser.length() > 0) {
    connected = client.connect(clientId.c_str(), config.mqttUser.c_str(), config.mqttPassword.c_str(),
                               availability.c_str(), 0, true, "offline");
  } else {
    connected = client.connect(clientId.c_str(), availability.c_str(), 0, true, "offline");
  }

  if (!connected) {
    Serial.print("MQTT connection failed, state: ");
    Serial.println(client.state());
    return;
  }

  publishGuarded(availability, "online", true);
  client.subscribe((baseTopic + "/slot/+/send").c_str());
  client.subscribe((baseTopic + "/slot/+/relearn").c_str());
  client.subscribe((baseTopic + "/slot/+/delete").c_str());
  client.subscribe((baseTopic + "/learn/next").c_str());
  client.subscribe((baseTopic + "/scan/start").c_str());
  client.subscribe((baseTopic + "/scan/cancel").c_str());
  // Retained contact state is explicitly reset to unknown after every
  // reconnect/boot until a fresh CRC-valid 2GIG observation confirms it.
  publishRxSlotBootStates();
  mqttPublishStatus();
  if (config.homeAssistantDiscovery) mqttPublishDiscovery();
  Serial.print("MQTT connected, base topic: ");
  Serial.println(baseTopic);
}

void publishRxIfNew() {
  if (!client.connected()) return;
  const RawFrameInfo info = Radio.getLastFrameInfo();
  if (!info.available || info.sequence == lastPublishedSequence) return;
  lastPublishedSequence = info.sequence;

  JsonDocument doc;
  doc["sequence"] = info.sequence;
  doc["pulse_count"] = info.pulseCount;
  doc["duration_us"] = info.durationUs;
  doc["rssi_dbm"] = info.rssiDbm;
  doc["frequency_mhz"] = Radio.getFrequency();
  String payload;
  serializeJson(doc, payload);
  const String topic = baseTopic + "/radio/rx";
  publishGuarded(topic, payload.c_str(), false);
}


void processPendingLearn() {
  if (!pendingLearnActive) return;
  const LearnCaptureInfo capture = Radio.getLearnCaptureInfo();
  if (capture.state != LearnState::PREVIEW_READY || !capture.available) return;

  const uint16_t count = Radio.copyLearnRaw(openrfScratch, OPENRF_MAX_RAW_PULSES);
  uint32_t fingerprint = 0;
  const bool ok = count > 0 && rfFrequencySupported(capture.frequencyMHz) && storageSaveSlot(
      pendingLearnSlot, pendingLearnName, capture.frequencyMHz, openrfScratch,
      count, capture.durationUs, &fingerprint);

  const uint8_t completedSlot = pendingLearnSlot;
  pendingLearnActive = false;
  pendingLearnSlot = 0;
  pendingLearnName = "";
  Radio.discardLearnCapture();
  Radio.cancelTemporaryOperation();

  const String stateTopic = baseTopic + "/slot/" + String(completedSlot) + "/state";
  publishGuarded(stateTopic, ok ? "learned" : "learn_error", true);
  publishLearnState(ok ? "saved" : "save_error", completedSlot);

  if (ok) {
    mqttPublishStatus();
    if (config.homeAssistantDiscovery) mqttPublishDiscovery();
    Serial.print("MQTT learn saved slot ");
    Serial.print(completedSlot);
    Serial.print(", fingerprint ");
    Serial.println(fingerprint, HEX);
  } else {
    Serial.print("MQTT learn save failed for slot ");
    Serial.println(completedSlot);
  }
}
}  // namespace

bool publishRxSlotPayload(uint8_t slot, const RxSlotInfo& info,
                          const char* eventName, bool publishEvent) {
  if (!client.connected()) return false;
  JsonDocument doc;
  doc["event"] = eventName ? eventName : "observation";
  doc["observation_type"] = info.stateTransition ? "transition" :
      (info.heartbeat ? "heartbeat" : "observation");
  doc["slot"] = slot;
  doc["name"] = info.name;
  doc["protocol"] = info.protocol;
  doc["device_id"] = info.deviceId;
  doc["command"] = info.command;
  doc["symbols"] = info.symbolCount;
  doc["code"] = info.code;
  doc["quality"] = info.lastQuality;
  doc["rssi_dbm"] = info.lastRssi;
  doc["channel"] = info.channel;
  doc["event_code"] = info.event;
  if (info.statusByteKnown) doc["status_byte"] = info.statusByte;
  else doc["status_byte"] = nullptr;
  doc["contact_open"] = info.contactOpen;
  doc["contact_state"] = securityContactStateName(info.contactState);
  doc["previous_contact_state"] = securityContactStateName(info.previousContactState);
  doc["state_transition"] = info.stateTransition;
  doc["state_known"] = info.stateKnown;
  doc["state_confirmed"] = info.stateKnown;
  doc["last_transition_ms"] = info.lastTransitionMs;
  doc["transition_count"] = info.transitionCount;
  doc["reed_open"] = info.reedOpen;
  doc["alarm"] = info.alarm;
  doc["tamper"] = info.tamper;
  doc["battery_low"] = info.batteryLow;
  doc["heartbeat"] = info.heartbeat;
  doc["last_seen_ms"] = info.lastSeenMs;
  String payload; serializeJson(doc, payload);
  const String securityTopic = baseTopic + "/security/" + securityDeviceKey(slot, info);
  const String topic = securityTopic + "/event";
  const bool eventPublished = !publishEvent || publishGuarded(topic, payload.c_str(), false);
  const bool statePublished = publishGuarded(
      securityTopic + "/state",
      payload.c_str(), true);
  const bool diagnosticsPublished = publishGuarded(
      securityTopic + "/diagnostics", payload.c_str(), true);
  return eventPublished && statePublished && diagnosticsPublished;
}

bool mqttPublishRxSlotEvent(uint8_t slot, const RxSlotInfo& info) {
  return publishRxSlotPayload(slot, info, "pressed", true);
}

void publishRxSlotBootStates() {
  for (uint8_t slot = 1; slot <= OPENRF_RX_SLOT_COUNT; ++slot) {
    const RxSlotInfo info = rxSlotGetInfo(slot);
    if (!info.used || !info.enabled || !info.protocol.equalsIgnoreCase("2GIG")) continue;
    publishRxSlotPayload(slot, info, "boot", false);
    runtimeGuardFeed();
  }
}

void mqttBegin() {
  baseTopic = "openrf/sentinel/" + sanitizeTopicPart(config.hostname);
#ifdef ESP32
  clientId = sanitizeTopicPart(config.hostname) + "-" + String((uint32_t)(ESP.getEfuseMac() & 0xFFFFFFFF), HEX);
#else
  clientId = sanitizeTopicPart(config.hostname) + "-" + String(ESP.getChipId(), HEX);
#endif
  client.setServer(config.mqttHost.c_str(), config.mqttPort);
  client.setCallback(callback);
  client.setBufferSize(1024);
  // PubSubClient's default 15-second connect/read timeout is longer than the
  // ESP32 loop-task watchdog window. A broker or Wi-Fi transition must fail
  // fast enough for the normal loop to keep servicing the door receiver and
  // feed the watchdog before retrying.
  client.setSocketTimeout(2);
  // PubSubClient's timeout governs reads. Also bound the underlying ESP32
  // client's connect/read/write socket options while the loop watchdog is
  // armed.
  networkClient.setTimeout(2);
  lastConnectAttemptMs = millis() - 5000;

  if (config.mqttEnabled) {
    Serial.print("MQTT enabled, broker: ");
    Serial.print(config.mqttHost);
    Serial.print(':');
    Serial.println(config.mqttPort);
  } else {
    Serial.println("MQTT disabled");
  }
}

void mqttLoop() {
  if (!config.mqttEnabled) return;
  connectIfNeeded();
  if (!client.connected()) return;
  client.loop();
  runtimeGuardFeed();
  const bool previousDiscoveryService = discoveryWebServiceAllowed;
  discoveryWebServiceAllowed = true;
  processPendingLearn();
  runtimeGuardFeed();
  publishRxIfNew();
  runtimeGuardFeed();
  // A scan has five retained result topics. The publisher sends one state or
  // result message per loop pass so an explicit scan cannot monopolize HTTP,
  // CC1101 RX, or the loop watchdog with a synchronous retained-message burst.
  publishScanStatusInternal();
  if (discoveryPending && config.homeAssistantDiscovery) mqttPublishDiscovery();
  if (millis() - lastStatusPublishMs >= 5000UL) {
    mqttPublishStatus();
    lastStatusPublishMs = millis();
  }
  discoveryWebServiceAllowed = previousDiscoveryService;
  runtimeGuardFeed();
}

bool mqttIsConnected() { return client.connected(); }

const char* mqttStateName() {
  if (!config.mqttEnabled) return "disabled";
  if (!wifiStationConnected()) return "waiting_for_wifi";
  return client.connected() ? "connected" : "disconnected";
}

String mqttBaseTopic() { return baseTopic; }
int mqttLastError() { return client.state(); }

void mqttPublishStatus() {
  if (!client.connected()) return;
  const RadioStatus status = Radio.getStatus();
  JsonDocument doc;
  doc["online"] = true;
  doc["ip"] = WiFi.localIP().toString();
  doc["radio"] = Radio.getModeName();
  doc["frequency_mhz"] = Radio.getFrequency();
  doc["active_profile"] = Radio.profileName(status.activeProfile);
  doc["two_gig_monitoring"] = status.twoGigMonitoring;
  doc["home_profile_verified"] = status.homeProfileVerified;
  doc["temporary_mode"] = status.temporaryMode;
  doc["restore_pending"] = status.restorePending;
  doc["restore_attempts"] = status.restoreAttempts;
  doc["operation_name"] = status.operationName;
  doc["operation_frequency_mhz"] = status.operationFrequencyMHz;
  doc["temporary_mode_remaining_ms"] = status.temporaryModeRemainingMs;
  doc["last_operation_success"] = status.lastOperation.success;
  doc["last_operation_restored"] = status.lastOperation.restored;
  doc["last_operation_work_succeeded"] = status.lastOperation.workSucceeded;
  doc["last_operation_message"] = status.lastOperation.message;
  doc["last_operation_frequency_mhz"] = status.lastOperation.frequencyMHz;
  doc["last_operation_home_unavailable_ms"] = status.lastOperation.homeUnavailableMs;
  const RadioDiagnostics diagnostics = Radio.getDiagnostics();
  doc["home_profile_unavailable_ms"] = diagnostics.homeProfileUnavailableMs;
  doc["restore_failures"] = diagnostics.restoreFailures;
  doc["restore_successes"] = diagnostics.restoreSuccesses;
  doc["max_loop_time_us"] = diagnostics.maxLoopTimeUs;
  doc["storage_reformatted"] = storageWasReformatted();
  doc["slots_used"] = storageCountUsedSlots();
  runtimeGuardFeed();
  doc["rx_slots_used"] = rxSlotCountUsed();
  runtimeGuardFeed();
  const ScanStatus scan = scanGetStatus();
  doc["scan_state"] = scanStateName(scan.state);
  doc["scan_active"] = scanIsActive();
  doc["scan_current_index"] = scan.currentIndex;
  doc["scan_completed_count"] = scan.completedCount;
  doc["scan_remaining_ms"] = scan.currentRemainingMs;
  doc["scan_sequence"] = scan.sequence;
  String payload;
  serializeJson(doc, payload);
  publishGuarded(baseTopic + "/health", payload.c_str(), true);
  publishGuarded(baseTopic + "/radio/status", payload.c_str(), true);
}

void publishScanStatusInternal(bool force) {
  if (!client.connected()) return;
  const ScanStatus scan = scanGetStatus();
  const bool sequenceChanged = scan.sequence != scanPublishSequence;
  if (sequenceChanged) {
    scanPublishSequence = scan.sequence;
    scanPublishResultIndex = 0;
  }
  if (force) scanPublishResultIndex = 0;

  const bool publishState = force || sequenceChanged ||
      millis() - lastScanStatePublishMs >= 1000UL;
  const bool publishResult = scanPublishResultIndex < OPENRF_MAX_SCAN_FREQUENCIES;
  if (!publishState && !publishResult) return;

  if (publishState) {
    JsonDocument state;
    state["state"] = scanStateName(scan.state);
    state["active"] = scanIsActive();
    state["label"] = String(scan.label);
    state["message"] = String(scan.message);
    state["receive_only"] = scan.receiveOnly;
    state["home_profile_verified"] = scan.homeProfileVerified;
    state["current_index"] = scan.currentIndex;
    state["completed_count"] = scan.completedCount;
    state["current_remaining_ms"] = scan.currentRemainingMs;
    state["dwell_ms"] = scan.plan.dwellMs;
    state["sequence"] = scan.sequence;
    String statePayload;
    serializeJson(state, statePayload);
    publishGuarded(baseTopic + "/scan/state", statePayload.c_str(), true);
    lastScanStatePublishMs = millis();
  }

  if (publishResult) {
    const uint8_t index = scanPublishResultIndex++;
    JsonDocument resultDoc;
    ScanResult result;
    if (!scanGetResult(index, result)) {
      resultDoc["available"] = false;
      resultDoc["index"] = index;
    } else {
      resultDoc["available"] = true;
      resultDoc["index"] = result.index;
      resultDoc["frequency_mhz"] = result.frequencyMHz;
      resultDoc["dwell_ms"] = result.dwellMs;
      resultDoc["signal_seen"] = result.signalSeen;
      resultDoc["accepted"] = result.accepted;
      resultDoc["status"] = String(result.status);
      resultDoc["message"] = String(result.message);
      resultDoc["candidate_frames"] = result.candidateFrames;
      resultDoc["rssi_dbm"] = result.rssiDbm;
      resultDoc["noise_floor_dbm"] = result.noiseFloorDbm;
      resultDoc["pulse_count"] = result.pulseCount;
      resultDoc["duration_us"] = result.durationUs;
      resultDoc["repeat_count"] = result.repeatCount;
      resultDoc["quality"] = result.quality;
      resultDoc["decoded_frames"] = result.decodedFrames;
      resultDoc["unknown_frames"] = result.unknownFrames;
      resultDoc["decoder"] = "OpenRF universal decoder";
      resultDoc["decoder_version"] = FW_VERSION;
      resultDoc["protocol"] = String(result.protocol);
      resultDoc["encoding"] = String(result.encoding);
    }
    String resultPayload;
    serializeJson(resultDoc, resultPayload);
    publishGuarded(baseTopic + "/scan/result/" + String(index),
                   resultPayload.c_str(), true);
    serviceDiscoveryLoop();
  }
}

void mqttPublishScanStatus() {
  publishScanStatusInternal(true);
}

void mqttPublishDiscovery() {
  if (!config.homeAssistantDiscovery) { discoveryPending = false; return; }
  if (!client.connected()) { discoveryPending = true; return; }
  discoveryPending = true;

  const String id = deviceIdentifier();
  const String availability = baseTopic + "/availability";


  // Learn the next valid RF signal into the first empty slot.
  {
    JsonDocument doc;
    doc["name"] = "Learn next empty slot";
    doc["unique_id"] = id + "_learn_next";
    doc["command_topic"] = baseTopic + "/learn/next";
    doc["payload_press"] = "PRESS";
    doc["availability_topic"] = availability;
    doc["icon"] = "mdi:remote-plus";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/button/" + id + "/learn_next/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Learn state";
    doc["unique_id"] = id + "_learn_state";
    doc["state_topic"] = baseTopic + "/learn/state";
    doc["value_template"] = "{{ value_json.state }}";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:school";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/learn_state/config", doc);
  }

  // Diagnostic bridge status sensor.
  {
    JsonDocument doc;
    doc["name"] = "Status";
    doc["unique_id"] = id + "_status";
    doc["state_topic"] = baseTopic + "/availability";
    doc["payload_available"] = "online";
    doc["payload_not_available"] = "offline";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:radio-tower";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/status/config", doc);
  }

  // The shared status topic is intentionally small and human-readable so a
  // Home Assistant dashboard can explain why appliance control is temporarily
  // unavailable without inspecting raw MQTT traffic.
  {
    JsonDocument doc;
    doc["name"] = "RF profile";
    doc["unique_id"] = id + "_rf_profile";
    doc["state_topic"] = baseTopic + "/radio/status";
    doc["value_template"] = "{{ value_json.active_profile }}";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:tune-vertical";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/rf_profile/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Door monitoring";
    doc["unique_id"] = id + "_door_monitoring";
    doc["state_topic"] = baseTopic + "/radio/status";
    doc["value_template"] = "{{ value_json.two_gig_monitoring | lower }}";
    doc["payload_on"] = "true";
    doc["payload_off"] = "false";
    doc["device_class"] = "connectivity";
    doc["availability_topic"] = availability;
    doc["icon"] = "mdi:door-closed-lock";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/binary_sensor/" + id + "/door_monitoring/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "RF operation";
    doc["unique_id"] = id + "_rf_operation";
    doc["state_topic"] = baseTopic + "/radio/status";
    doc["value_template"] = "{{ value_json.operation_name | default('idle') }}";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:progress-clock";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/rf_operation/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "RF operation remaining";
    doc["unique_id"] = id + "_rf_operation_remaining";
    doc["state_topic"] = baseTopic + "/radio/status";
    doc["value_template"] = "{{ value_json.temporary_mode_remaining_ms }}";
    doc["unit_of_measurement"] = "ms";
    doc["state_class"] = "measurement";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:timer-outline";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/rf_operation_remaining/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Last RF operation";
    doc["unique_id"] = id + "_last_rf_operation";
    doc["state_topic"] = baseTopic + "/radio/status";
    doc["value_template"] = "{{ value_json.last_operation_message }}";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:message-text-outline";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/last_rf_operation/config", doc);
  }

  // Passive discovery is an explicit receive-only operation. The default
  // MQTT button uses the same four curated frequencies as the Web UI and
  // never includes the 345 MHz home profile.
  {
    JsonDocument doc;
    doc["name"] = "Start passive discovery scan";
    doc["unique_id"] = id + "_scan_start";
    doc["command_topic"] = baseTopic + "/scan/start";
    doc["payload_press"] =
        "{\"label\":\"Passive discovery scan\",\"dwell_seconds\":3,\"frequencies_mhz\":[315,433.92,868.35,915]}";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "config";
    doc["icon"] = "mdi:radar";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/button/" + id + "/scan_start/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Cancel passive discovery scan";
    doc["unique_id"] = id + "_scan_cancel";
    doc["command_topic"] = baseTopic + "/scan/cancel";
    doc["payload_press"] = "PRESS";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "config";
    doc["icon"] = "mdi:stop-circle-outline";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/button/" + id + "/scan_cancel/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Scan state";
    doc["unique_id"] = id + "_scan_state";
    doc["state_topic"] = baseTopic + "/scan/state";
    doc["value_template"] = "{{ value_json.state }}";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:radar";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/scan_state/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Scan frequency";
    doc["unique_id"] = id + "_scan_frequency";
    doc["state_topic"] = baseTopic + "/radio/status";
    doc["value_template"] =
        "{{ value_json.scan_active and value_json.operation_frequency_mhz or 0 }}";
    doc["unit_of_measurement"] = "MHz";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:radio";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/scan_frequency/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Scan time remaining";
    doc["unique_id"] = id + "_scan_remaining";
    doc["state_topic"] = baseTopic + "/scan/state";
    doc["value_template"] = "{{ value_json.current_remaining_ms }}";
    doc["unit_of_measurement"] = "ms";
    doc["state_class"] = "measurement";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:timer-sand";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/scan_remaining/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Last scan result";
    doc["unique_id"] = id + "_scan_last_result";
    doc["state_topic"] = baseTopic + "/scan/result/0";
    doc["value_template"] = "{{ value_json.status | default('none') }}";
    doc["json_attributes_topic"] = baseTopic + "/scan/result/0";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:signal-variant";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/scan_last_result/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Last scan quality";
    doc["unique_id"] = id + "_scan_quality";
    doc["state_topic"] = baseTopic + "/scan/result/0";
    doc["value_template"] = "{{ value_json.quality | default(0) }}";
    doc["json_attributes_topic"] = baseTopic + "/scan/result/0";
    doc["unit_of_measurement"] = "%";
    doc["state_class"] = "measurement";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:signal";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/scan_quality/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Last scan RSSI";
    doc["unique_id"] = id + "_scan_rssi";
    doc["state_topic"] = baseTopic + "/scan/result/0";
    doc["value_template"] = "{{ value_json.rssi_dbm | default(-127) }}";
    doc["json_attributes_topic"] = baseTopic + "/scan/result/0";
    doc["unit_of_measurement"] = "dBm";
    doc["device_class"] = "signal_strength";
    doc["state_class"] = "measurement";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:signal-cellular-3";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/scan_rssi/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Last scan protocol";
    doc["unique_id"] = id + "_scan_protocol";
    doc["state_topic"] = baseTopic + "/scan/result/0";
    doc["value_template"] = "{{ value_json.protocol | default('Unknown') }}";
    doc["json_attributes_topic"] = baseTopic + "/scan/result/0";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:code-braces";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/scan_protocol/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Last scan candidates";
    doc["unique_id"] = id + "_scan_candidates";
    doc["state_topic"] = baseTopic + "/scan/result/0";
    doc["value_template"] = "{{ value_json.candidate_frames | default(0) }}";
    doc["json_attributes_topic"] = baseTopic + "/scan/result/0";
    doc["state_class"] = "measurement";
    doc["availability_topic"] = availability;
    doc["entity_category"] = "diagnostic";
    doc["icon"] = "mdi:counter";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/scan_candidates/config", doc);
  }

  // Last received RAW frame metrics.
  {
    JsonDocument doc;
    doc["name"] = "Last RF pulse count";
    doc["unique_id"] = id + "_rx_pulses";
    doc["state_topic"] = baseTopic + "/radio/rx";
    doc["value_template"] = "{{ value_json.pulse_count }}";
    doc["availability_topic"] = availability;
    doc["icon"] = "mdi:pulse";
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/rx_pulses/config", doc);
  }
  {
    JsonDocument doc;
    doc["name"] = "Last RF RSSI";
    doc["unique_id"] = id + "_rx_rssi";
    doc["state_topic"] = baseTopic + "/radio/rx";
    doc["value_template"] = "{{ value_json.rssi_dbm }}";
    doc["unit_of_measurement"] = "dBm";
    doc["device_class"] = "signal_strength";
    doc["state_class"] = "measurement";
    doc["availability_topic"] = availability;
    addDevice(doc);
    publishDiscoveryDocument("homeassistant/sensor/" + id + "/rx_rssi/config", doc);
  }

  // One Home Assistant button for every saved slot. Empty slots remove any
  // previously retained discovery entry, so deleted slots disappear from HA.
  for (uint8_t slot = 1; slot <= OPENRF_SLOT_COUNT; slot++) {
    const SlotInfo info = storageGetSlotInfo(slot);
    const String discoveryTopic = "homeassistant/button/" + id + "/slot_" + String(slot) + "/config";

    if (!info.used) {
      publishGuarded(discoveryTopic, "", true);
      publishGuarded("homeassistant/button/" + id + "/slot_" + String(slot) + "_relearn/config", "", true);
      publishGuarded("homeassistant/button/" + id + "/slot_" + String(slot) + "_delete/config", "", true);
      serviceDiscoveryLoop();
      continue;
    }

    {
      JsonDocument doc;
      doc["name"] = info.name;
      doc["unique_id"] = id + "_slot_" + String(slot);
      doc["command_topic"] = baseTopic + "/slot/" + String(slot) + "/send";
      doc["payload_press"] = "PRESS";
      doc["availability_topic"] = availability;
      doc["icon"] = "mdi:remote";
      addDevice(doc);
      publishDiscoveryDocument(discoveryTopic, doc);
    }
    {
      JsonDocument doc;
      doc["name"] = info.name + " Relearn";
      doc["unique_id"] = id + "_slot_" + String(slot) + "_relearn";
      doc["command_topic"] = baseTopic + "/slot/" + String(slot) + "/relearn";
      doc["payload_press"] = "PRESS";
      doc["availability_topic"] = availability;
      doc["icon"] = "mdi:refresh";
      addDevice(doc);
      publishDiscoveryDocument("homeassistant/button/" + id + "/slot_" + String(slot) + "_relearn/config", doc);
    }
    {
      JsonDocument doc;
      doc["name"] = info.name + " Delete";
      doc["unique_id"] = id + "_slot_" + String(slot) + "_delete";
      doc["command_topic"] = baseTopic + "/slot/" + String(slot) + "/delete";
      doc["payload_press"] = "PRESS";
      doc["availability_topic"] = availability;
      doc["icon"] = "mdi:delete";
      addDevice(doc);
      publishDiscoveryDocument("homeassistant/button/" + id + "/slot_" + String(slot) + "_delete/config", doc);
    }
  }

  // RX slots are exposed as persistent 345 MHz security sensors.
  for (uint8_t slot = 1; slot <= OPENRF_RX_SLOT_COUNT; slot++) {
    const RxSlotInfo info = rxSlotGetInfo(slot);
    const String securityTopic = baseTopic + "/security/" + securityDeviceKey(slot, info);
    const String topic = "homeassistant/device_automation/" + id + "/rx_slot_" + String(slot) + "/config";
    if (!info.used || !info.enabled) {
      publishGuarded(topic, "", true);
      for (const char* suffix : {"contact", "alarm", "tamper", "battery", "event", "status_byte", "rssi", "last_seen"}) {
        publishGuarded("homeassistant/binary_sensor/" + id + "/rx_slot_" + String(slot) + "_" + suffix + "/config", "", true);
        publishGuarded("homeassistant/sensor/" + id + "/rx_slot_" + String(slot) + "_" + suffix + "/config", "", true);
      }
      publishGuarded("homeassistant/binary_sensor/" + id + "/rx_slot_" + String(slot) + "/config", "", true);
      serviceDiscoveryLoop(); continue;
    }
    JsonDocument doc;
    doc["automation_type"] = "trigger";
    doc["type"] = "button_short_press";
    doc["subtype"] = "rx_slot_" + String(slot);
    doc["topic"] = securityTopic + "/event";
    doc["value_template"] = "{{ value_json.event }}";
    doc["payload"] = "pressed";
    addSecuritySensorDevice(doc, slot, info);
    publishDiscoveryDocument(topic, doc);

    const String stateTopic = securityTopic + "/state";
    auto publishSecurityEntity = [&](const char* domain, const char* suffix, const char* name,
                                     const char* valueTemplate, const char* icon) {
      JsonDocument entity;
      entity["name"] = String(info.name) + " " + name;
      entity["unique_id"] = id + "_rx_slot_" + String(slot) + "_" + suffix;
      entity["state_topic"] = stateTopic;
      entity["value_template"] = valueTemplate;
      entity["availability_topic"] = availability;
      entity["icon"] = icon;
      if (String(domain) == "binary_sensor") {
        if (String(suffix) == "contact") {
          entity["payload_on"] = "open";
          entity["payload_off"] = "closed";
          entity["device_class"] = "door";
        } else if (String(suffix) == "alarm") {
          entity["payload_on"] = "true";
          entity["payload_off"] = "false";
          entity["device_class"] = "safety";
        } else if (String(suffix) == "tamper") {
          entity["payload_on"] = "true";
          entity["payload_off"] = "false";
          entity["device_class"] = "problem";
        } else if (String(suffix) == "battery") {
          entity["payload_on"] = "true";
          entity["payload_off"] = "false";
          entity["device_class"] = "battery";
        }
      } else if (String(suffix) == "rssi") {
        entity["unit_of_measurement"] = "dBm";
        entity["device_class"] = "signal_strength";
        entity["state_class"] = "measurement";
      }
      addSecuritySensorDevice(entity, slot, info);
      publishDiscoveryDocument("homeassistant/" + String(domain) + "/" + id + "/rx_slot_" + String(slot) + "_" + suffix + "/config", entity);
    };
    publishSecurityEntity("binary_sensor", "contact", "Contact", "{{ value_json.contact_state }}", "mdi:door");
    publishSecurityEntity("binary_sensor", "alarm", "Alarm", "{{ value_json.alarm | lower }}", "mdi:shield-alert");
    publishSecurityEntity("binary_sensor", "tamper", "Tamper", "{{ value_json.tamper | lower }}", "mdi:alert-octagon");
    publishSecurityEntity("binary_sensor", "battery", "Low Battery", "{{ value_json.battery_low | lower }}", "mdi:battery-alert");
    publishSecurityEntity("sensor", "event", "Event Code", "{{ value_json.event_code }}", "mdi:code-tags");
    publishSecurityEntity("sensor", "status_byte", "Raw Status Byte", "{{ value_json.status_byte }}", "mdi:counter");
    publishSecurityEntity("sensor", "rssi", "Signal Strength", "{{ value_json.rssi_dbm }}", "mdi:signal");
    publishSecurityEntity("sensor", "last_seen", "Last Seen", "{{ value_json.last_seen_ms }}", "mdi:clock-outline");
    publishGuarded("homeassistant/binary_sensor/" + id + "/rx_slot_" + String(slot) + "/config", "", true);
  }

  discoveryPending = false;
  Serial.print("Home Assistant discovery published, TX slots: ");
  Serial.print(storageCountUsedSlots());
  Serial.print(", RX slots: ");
  Serial.println(rxSlotCountUsed());
}
