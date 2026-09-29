#pragma once
// Troll Bot — over-the-air updates: ArduinoOTA (pio -e esp32s3_ota -t upload) and
// a browser upload at POST /update served by the web panel. Both ask for devicePassword()
// (settings_store.h); espota needs `--auth=<password>` in upload_flags.
#include <Arduino.h>

class AsyncWebServer;
class AsyncWebServerRequest;

namespace troll {

// Decides whether an upload request may write flash (logged in, sent by the panel page).
using OtaGuardFn = bool (*)(AsyncWebServerRequest* req);
// Parks the body: wheels stopped, prank stopped, brain asleep. Must not block.
using OtaParkFn = void (*)();

void otaBegin(const char* hostname);
void otaLoop();                                  // comms task
// Registers POST /update (firmware) and /updatefs (LittleFS). Without a guard every upload
// is accepted.
void otaAttachHttp(AsyncWebServer& server, OtaGuardFn allowed = nullptr);
bool otaInProgress();

// Module-internal (web/): called when an update starts and before a scheduled restart.
void otaSetParkHook(OtaParkFn park);

// Module-internal (web/): restart after the HTTP response has left. Used by the OTA upload
// handlers and by POST /api/reboot in the panel. Parks the body first.
void otaScheduleRestart(uint32_t delayMs);

}  // namespace troll
