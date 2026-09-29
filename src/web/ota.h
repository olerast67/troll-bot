#pragma once
// Troll Bot — over-the-air updates: ArduinoOTA (pio -e esp32s3_ota -t upload) and
// a browser upload at POST /update served by the web panel.
#include <Arduino.h>

class AsyncWebServer;

namespace troll {

void otaBegin(const char* hostname);
void otaLoop();                                  // comms task
void otaAttachHttp(AsyncWebServer& server);      // registers POST /update (firmware) and /updatefs (LittleFS)
bool otaInProgress();

// Module-internal (web/): restart after the HTTP response has left. Used by the OTA upload
// handlers and by POST /api/reboot in the panel.
void otaScheduleRestart(uint32_t delayMs);

}  // namespace troll
