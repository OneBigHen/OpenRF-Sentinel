# ESP32 Management Authentication Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Protect every ESP32-served management surface with a persisted hardware-generated token while preserving deterministic 345 MHz Sentinel behavior.

**Architecture:** Extend the existing LittleFS `AppConfig` with `web_token`; generate and migrate it before `webBegin()`. Keep route policy and token comparison in a small reusable auth module, then add one shared `requireWebAuth()` gate at the existing WebServer callback boundary, including multipart upload callbacks. Use native HTTP Basic Auth so existing UI fetch calls remain unchanged.

**Tech Stack:** Arduino C++, ESP32/ESP8266 Arduino WebServer, LittleFS, ArduinoJson, existing g++ host-test harness.

## Global Constraints

- Preserve deterministic continuous 345 MHz 2GIG monitoring as the highest-priority function.
- AI, Explorer, MQTT, UI, and auth failures must not mutate trusted door state.
- No new third-party dependency.
- Never expose the management token through HTTP, MQTT, status JSON, or tracked artifacts.
- Plain HTTP remains a deployment limitation and must stay documented separately.
- Firmware and host verification must be fresh before any completion claim.

---

### Task 1: Add the tested auth-policy seam

**Files:**
- Create: `include/web_auth.h`
- Create: `src/web_auth.cpp`
- Create: `test/host/web_auth_test.cpp`
- Modify: `tools/run_host_tests.sh`

**Interfaces:**
- Produces `bool webAuthTokenMatches(const char*, const char*)`.
- Produces `bool webAuthRouteRequiresAuthentication(const char* path)`.
- Produces `bool webAuthTokenIsValid(const char*)` for generated/persisted token validation.

- [x] **Step 1: Write the failing test**

Add independent assertions that all firmware pages and `/api/` routes require auth, that `/api/system/*` and upload paths are protected, that non-management unknown paths are not classified as public management routes, that exact token equality passes, a one-character change fails, empty/null values fail, and valid tokens are exactly 64 lowercase hexadecimal characters.

- [x] **Step 2: Run the focused test to verify it fails**

Run: `g++ -std=c++11 -Wall -Wextra -Itest/host -Iinclude test/host/web_auth_test.cpp src/web_auth.cpp -o /tmp/openrf-web-auth-test && /tmp/openrf-web-auth-test`

Expected: compile failure because the auth interface does not exist.

- [x] **Step 3: Write the minimal implementation**

Implement route classification without framework dependencies and compare tokens in constant time. Use a fixed 32-byte random value rendered as 64 hex characters; use `esp_random()` on ESP32 and `os_random()` on ESP8266. Do not return the generated token through any network API.

- [x] **Step 4: Run the focused test to verify it passes**

Run the same compile/run command and require exit code 0 with `PASS web auth policy`.

- [x] **Step 5: Commit**

```bash
git add include/web_auth.h src/web_auth.cpp test/host/web_auth_test.cpp tools/run_host_tests.sh
git commit -m "test: define ESP32 management auth policy"
```

### Task 2: Persist and migrate the management token

**Files:**
- Modify: `include/config.h`
- Modify: `src/config.cpp`
- Modify: `src/main.cpp`
- Test: `test/host/web_auth_test.cpp` for pure validation only

**Interfaces:**
- `AppConfig::webToken` is the only persisted management credential.
- `configBegin()` loads an existing token or generates and saves one before `webBegin()`.
- `configToJson()` reports only `web_password_set`/`web_auth_configured` as a boolean, never the token.

- [x] **Step 1: Extend the failing test**

Add validation cases for accepted 64-character lowercase hexadecimal tokens and rejection of empty, short, uppercase, and non-hex values.

- [x] **Step 2: Run the focused test and verify the new cases fail**

Run the focused auth test command; the new validation cases must fail before implementation.

- [x] **Step 3: Implement persistence and migration**

Load `web_token` from `/config.json`; if absent or invalid, generate a token, assign it in RAM, call `configSave()`, and print the token once with a warning if persistence fails. Write only the boolean configuration status in `configToJson()`. Keep existing Wi-Fi/MQTT password behavior unchanged.

- [x] **Step 4: Run focused tests and compile both platform targets**

Run the auth test, `./tools/run_host_tests.sh`, `pio run -e esp32dev`, and `pio run -e nodemcuv2`. Require all exit codes 0.

- [x] **Step 5: Commit**

```bash
git add include/config.h src/config.cpp src/main.cpp test/host/web_auth_test.cpp
git commit -m "feat: persist ESP32 management token"
```

### Task 3: Gate every existing WebServer callback

**Files:**
- Modify: `src/web.cpp`
- Modify: `include/web.h` only if the shared helper needs a declaration
- Modify: `data/app.js` only if a browser-facing auth error message is required
- Modify: `include/builtin_page.h` only to keep first-boot fetch behavior compatible

**Interfaces:**
- `requireWebAuth()` returns false after sending `401` and returns true only for valid Basic Auth credentials.
- Every route registered by `webBegin()` invokes the gate before its existing handler.
- Multipart upload callbacks reject unauthenticated upload chunks before opening/writing files.

- [x] **Step 1: Add a failing source-level integration assertion**

Add a small script/test that counts the route registrations and verifies every registration is wrapped by the shared auth callback pattern, including `/api/system/restore`, `/api/system/ota`, `/api/system/uploadfs`, and `/api/system/ui` upload callbacks. Keep this check textual and narrow; it must fail against the current unguarded route table.

- [x] **Step 2: Run the integration assertion and verify it fails**

Run the script against `src/web.cpp`; expected failure lists unguarded routes.

- [x] **Step 3: Implement the shared gate**

Use the existing `server.authenticate("admin", config.webToken.c_str())` and `server.requestAuthentication()` APIs. Gate static UI and every API handler. For upload callbacks, return before any file open/write when auth fails; gate completion handlers as well. Do not add a bypass for setup AP or `confirm=replace-config`.

- [x] **Step 4: Run the integration assertion and firmware/host checks**

Require the source assertion, host tests, `pio run -e esp32dev`, `pio run -e nodemcuv2`, and existing Python tests to pass.

- [x] **Step 5: Commit**

```bash
git add src/web.cpp include/web.h data/app.js include/builtin_page.h tools tests
git commit -m "feat: authenticate ESP32 management routes"
```

### Task 4: Update evidence and review the security slice

**Files:**
- Modify: `docs/V2_STATUS.md`
- Modify: `artifacts/phase-13/RESULT.md`
- Create: `artifacts/phase-13/security-auth-evidence.md`

- [x] **Step 1: Record source/test/build evidence**

Record the exact commit SHA, host-test result, both PlatformIO build results, route-policy count, and the fact that live HTTP/serial provisioning remains blocked.

- [x] **Step 2: Run the complete required checks fresh**

Run `./tools/run_host_tests.sh`, the host Python test command used by CI, both PlatformIO builds, `git diff --check`, and the route assertion. Capture exit codes and counts in the evidence file.

- [x] **Step 3: Run focused two-axis source review**

Review the diff from the pre-slice SHA against the design and the pack's Phase 13 security requirement. Fix any standards/spec finding before proceeding.

- [x] **Step 4: Commit evidence**

```bash
git add docs/V2_STATUS.md artifacts/phase-13/RESULT.md artifacts/phase-13/security-auth-evidence.md
git commit -m "docs: record management auth evidence"
```

- [x] **Step 5: Push and verify remote parity**

Push `openrf-v2-production`, compare `git rev-parse HEAD` with `git ls-remote origin refs/heads/openrf-v2-production`, and wait for hosted CI on the exact SHA.
