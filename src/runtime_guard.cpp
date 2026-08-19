#include "runtime_guard.h"

#ifdef ESP32
#include <Arduino.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

#ifdef ESP32
namespace {
bool runtimeGuardArmed = false;
TaskHandle_t runtimeGuardTask = nullptr;

bool taskWdtAddCurrentTask() {
  const esp_err_t result = esp_task_wdt_add(nullptr);
  if (result == ESP_OK || result == ESP_ERR_INVALID_ARG) {
    runtimeGuardArmed = true;
    runtimeGuardTask = xTaskGetCurrentTaskHandle();
    return true;
  }
  return false;
}
}
#endif

const char* runtimeGuardResetReasonName(int resetReason) {
  switch (resetReason) {
    case 1: return "power_on";
    case 2: return "external";
    case 3: return "software";
    case 4: return "panic";
    case 5: return "interrupt_watchdog";
    case 6: return "task_watchdog";
    case 7: return "watchdog";
    case 8: return "brownout";
    case 9: return "sdio";
    default: return "unknown";
  }
}

const char* runtimeGuardResetReason() {
#ifdef ESP32
  return runtimeGuardResetReasonName(static_cast<int>(esp_reset_reason()));
#else
  return "not_applicable";
#endif
}

void runtimeGuardBegin() {
#ifdef ESP32
  // Arduino-ESP32 creates the loop task before setup(). The framework's task
  // watchdog is configured for a five-second panic/reset, but does not watch
  // that task until explicitly enabled. This makes a stalled loop self-recover.
  if (taskWdtAddCurrentTask()) {
    Serial.println(F("Runtime guard: loop task watchdog enabled"));
  } else {
    Serial.println(F("Runtime guard: loop task watchdog could not be enabled"));
  }
#endif
}

void runtimeGuardSuspend() {
#ifdef ESP32
  if (!runtimeGuardArmed || runtimeGuardTask != xTaskGetCurrentTaskHandle()) return;
  const esp_err_t result = esp_task_wdt_delete(nullptr);
  if (result == ESP_OK || result == ESP_ERR_NOT_FOUND) {
    runtimeGuardArmed = false;
    runtimeGuardTask = nullptr;
  }
#endif
}

void runtimeGuardResume() {
#ifdef ESP32
  if (runtimeGuardArmed) return;
  taskWdtAddCurrentTask();
#endif
}

void runtimeGuardFeed() {
#ifdef ESP32
  if (runtimeGuardArmed && runtimeGuardTask == xTaskGetCurrentTaskHandle()) {
    esp_task_wdt_reset();
  }
#endif
}
