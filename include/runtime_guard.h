#pragma once

// Normalized ESP reset-reason names are intentionally plain strings so the
// status API and host tests do not depend on ESP-IDF headers.
const char* runtimeGuardResetReasonName(int resetReason);
const char* runtimeGuardResetReason();

// Subscribes Arduino's loop task to the ESP32 task watchdog. It is a no-op on
// ESP8266, whose core keeps its watchdog enabled independently.
void runtimeGuardBegin();
void runtimeGuardSuspend();
void runtimeGuardResume();

// Feed the ESP32 loop watchdog from bounded cooperative work that can
// legitimately outlast one Arduino loop() iteration. This is a no-op on
// ESP8266, whose core manages its watchdog independently.
void runtimeGuardFeed();
