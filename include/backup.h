#pragma once

#include <Arduino.h>
#ifdef ESP32
  #include <WiFi.h>
#else
  #include <ESP8266WiFi.h>
#endif

size_t backupCalculateSize(uint16_t& fileCount);
bool backupStreamToClient(WiFiClient& client, String& error);
bool backupRestoreFromFile(const char* uploadPath, String& error);
