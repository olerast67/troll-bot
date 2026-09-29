// Troll Bot — over-the-air updates. Two paths:
//   * ArduinoOTA on UDP/TCP 3232 (`pio run -e esp32s3_ota -t upload`), serviced from the comms task;
//   * browser upload: POST /update (firmware) and POST /updatefs (LittleFS image) on the panel.
// The brain keeps running during an update; only otaInProgress() goes up so callers can see it.
#include "ota.h"
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <LittleFS.h>
#include <ESPAsyncWebServer.h>
#include <esp_timer.h>
#include "config.h"

namespace troll {

namespace {
constexpr uint16_t OTA_PORT              = 3232;
constexpr uint32_t HTTP_RESTART_DELAY_MS = 600;    // enough for the "OK" response to leave

volatile bool      inProgress_   = false;
bool               began_        = false;
bool               uploadOk_     = false;
uint8_t            lastPct_      = 0;
esp_timer_handle_t restartTimer_ = nullptr;

const char* targetName(int cmd) { return cmd == U_FLASH ? "firmware" : "filesystem"; }

void restartCallback(void*) { esp_restart(); }

// Shared upload handler for /update (U_FLASH) and /updatefs (U_SPIFFS).
void handleUpload(AsyncWebServerRequest* req, const String& filename, size_t index, uint8_t* data,
                  size_t len, bool final, int cmd) {
  (void)req;
  if (index == 0) {
    inProgress_ = true;
    uploadOk_   = false;
    log_i("ota: %s upload '%s' started", targetName(cmd), filename.c_str());
    if (cmd == U_SPIFFS) LittleFS.end();   // the image replaces the mounted partition
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, cmd)) {
      log_e("ota: begin failed: %s", Update.errorString());
      inProgress_ = false;
      return;
    }
  }
  if (Update.isRunning() && len > 0) {
    if (Update.write(data, len) != len) log_e("ota: write failed: %s", Update.errorString());
  }
  if (final) {
    if (Update.isRunning() && Update.end(true)) {
      uploadOk_ = true;
      log_i("ota: %s upload complete, %u bytes", targetName(cmd), (unsigned)(index + len));
    } else {
      log_e("ota: %s upload failed: %s", targetName(cmd), Update.errorString());
      Update.abort();
      if (cmd == U_SPIFFS) LittleFS.begin(true);   // get the sounds back if the image was bad
    }
    inProgress_ = false;
  }
}

// Runs after the last upload chunk: answer, then reboot into the new image.
void finishUpload(AsyncWebServerRequest* req) {
  const bool ok = uploadOk_ && !Update.hasError();
  AsyncWebServerResponse* r = req->beginResponse(ok ? 200 : 500, "text/plain; charset=utf-8",
                                                 ok ? "OK" : Update.errorString());
  r->addHeader("Connection", "close");
  req->send(r);
  if (ok) otaScheduleRestart(HTTP_RESTART_DELAY_MS);
}
}  // namespace

void otaBegin(const char* hostname) {
  ArduinoOTA.setHostname(hostname);
  ArduinoOTA.setPort(OTA_PORT);
  ArduinoOTA.setMdnsEnabled(false);       // WifiManager owns mDNS and announces _arduino._tcp itself
  ArduinoOTA.setRebootOnSuccess(true);
  ArduinoOTA.onStart([]() {
    inProgress_ = true;
    lastPct_    = 0;
    const int cmd = ArduinoOTA.getCommand();
    log_i("ota: %s update over the network started", targetName(cmd));
    if (cmd != U_FLASH) LittleFS.end();
  });
  ArduinoOTA.onEnd([]() {
    log_i("ota: network update complete, rebooting");
  });
  ArduinoOTA.onError([](ota_error_t err) {
    inProgress_ = false;
    log_e("ota: network update error %u", (unsigned)err);
    if (ArduinoOTA.getCommand() != U_FLASH) LittleFS.begin(true);
  });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    if (total == 0) return;
    const uint8_t pct = (uint8_t)((uint64_t)done * 100 / total);
    if (pct / 10 != lastPct_ / 10) {
      lastPct_ = pct;
      log_i("ota: %u%%", pct);
    }
  });
}

void otaLoop() {
  if (!began_) {
    // The UDP listener needs an interface: wait for the station or the access point.
    const wifi_mode_t mode = WiFi.getMode();
    const bool apUp = mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA;
    if (WiFi.status() != WL_CONNECTED && !apUp) return;
    ArduinoOTA.begin();
    began_ = true;
    log_i("ota: listening on port %u", OTA_PORT);
    return;
  }
  ArduinoOTA.handle();
}

void otaAttachHttp(AsyncWebServer& server) {
  server.on("/update", HTTP_POST, finishUpload,
            [](AsyncWebServerRequest* req, const String& filename, size_t index, uint8_t* data, size_t len, bool final) {
              handleUpload(req, filename, index, data, len, final, U_FLASH);
            });
  server.on("/updatefs", HTTP_POST, finishUpload,
            [](AsyncWebServerRequest* req, const String& filename, size_t index, uint8_t* data, size_t len, bool final) {
              handleUpload(req, filename, index, data, len, final, U_SPIFFS);
            });
}

bool otaInProgress() {
  return inProgress_;
}

void otaScheduleRestart(uint32_t delayMs) {
  if (restartTimer_ == nullptr) {
    esp_timer_create_args_t args = {};
    args.callback        = restartCallback;
    args.arg             = nullptr;
    args.dispatch_method = ESP_TIMER_TASK;
    args.name            = "restart";
    if (esp_timer_create(&args, &restartTimer_) != ESP_OK) {
      log_e("ota: restart timer failed, restarting now");
      esp_restart();
      return;
    }
  }
  esp_timer_stop(restartTimer_);
  esp_timer_start_once(restartTimer_, (uint64_t)delayMs * 1000ULL);
  log_i("ota: restart in %u ms", (unsigned)delayMs);
}

}  // namespace troll
