#include <Arduino.h>
#include <LittleFS.h>

#include "version.h"
#include "config.h"
#include "wifi.h"
#include "web.h"
#include "radio.h"
#include "mqtt.h"
#include "rxslots.h"
#include "runtime_guard.h"
#include "scan.h"
#include "storage.h"

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println();
  Serial.println(FW_NAME);
  Serial.println(FW_VERSION);

  // Mount without formatting first so a clean mount and a forced reformat are
  // distinguishable. formatOnFail(true) silently erases every saved TX slot,
  // RX slot (enrolled 2GIG doors), and setting to recover a corrupt or
  // never-formatted filesystem; that loss must be loud, not a quiet reset
  // back to empty that later looks like an RF/protocol failure.
#ifdef ESP32
  if (LittleFS.begin(false)) {
    Serial.println(F("LittleFS mounted"));
  } else {
    Serial.println(F("LittleFS mount failed; formatting (all TX/RX slots and settings will be lost)"));
    if (LittleFS.begin(true)) {
      storageNoteReformatted();
      Serial.println(F("LittleFS reformatted and mounted empty"));
    } else {
      Serial.println(F("LittleFS mount failed even after formatting"));
    }
  }
#else
  if (LittleFS.begin()) {
    Serial.println(F("LittleFS mounted"));
  } else {
    Serial.println(F("LittleFS mount failed"));
  }
#endif

  configBegin();
  wifiBegin();
  Radio.begin();
  mqttBegin();
  rxSlotsBegin();
  scanBegin();
  webBegin();
  // Arm the runtime watchdog only after storage, radio, MQTT, and HTTP
  // initialization have completed. Startup may legitimately spend several
  // seconds in flash and CC1101 setup; only the steady-state loop should be
  // subject to the recovery watchdog.
  runtimeGuardBegin();
  Serial.print(F("Free heap after startup: "));
  Serial.println(ESP.getFreeHeap());
}

void loop() {
  static uint32_t lastHealthLogMs = 0;
  // Service the CC1101 ISR/frame handoff and trusted Sentinel state before
  // any potentially slow network or HTTP work.
  Radio.loop();
  rxSlotsLoop();
  scanLoop();
  wifiLoop();
  webLoop();
  mqttLoop();
  runtimeGuardFeed();

  const uint32_t now = millis();
  if (now - lastHealthLogMs >= 300000UL) {
    lastHealthLogMs = now;
    Serial.print(F("Health: heap="));
    Serial.print(ESP.getFreeHeap());
#ifdef ESP8266
    Serial.print(F(", max_block="));
    Serial.print(ESP.getMaxFreeBlockSize());
    Serial.print(F(", fragmentation="));
    Serial.print(ESP.getHeapFragmentation());
    Serial.println(F("%"));
#else
    Serial.print(F(", min_free="));
    Serial.print(ESP.getMinFreeHeap());
    Serial.print(F(", max_alloc="));
    Serial.println(ESP.getMaxAllocHeap());
#endif
  }
}
