// Troll Bot — over-the-air updates. Two paths:
//   * ArduinoOTA on UDP/TCP 3232 (`pio run -e esp32s3_ota -t upload`), serviced from the comms task;
//   * browser upload: POST /update (firmware) and POST /updatefs (LittleFS image) on the panel.
// Both are protected with devicePassword(): ArduinoOTA by its own challenge, the browser upload
// by the guard the panel passes to otaAttachHttp() (the web server calls the upload callback
// before its middlewares run, so the first chunk has to be checked here).
// Before flash is written, and before any scheduled restart, the park hook stops the wheels
// and puts the brain to sleep; otaInProgress() goes up so the panel refuses to drive.
#include "ota.h"
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <LittleFS.h>
#include <ESPAsyncWebServer.h>
#include <esp_timer.h>
#include "config.h"
#include "core/types.h"
#include "settings_store.h"

namespace troll {

namespace {
constexpr uint16_t    OTA_PORT              = 3232;
constexpr uint32_t    HTTP_RESTART_DELAY_MS = 600;     // enough for the "OK" response to leave
constexpr uint32_t    UPLOAD_STALE_MS       = 30000;   // no chunk for this long: the upload is dead
constexpr const char* MSG_BUSY              = "Уже идёт другое обновление";
constexpr const char* MSG_NO_FILE           = "Файл не получен";

volatile bool      inProgress_   = false;
bool               began_        = false;
uint8_t            lastPct_      = 0;
esp_timer_handle_t restartTimer_ = nullptr;
OtaGuardFn         guard_        = nullptr;
OtaParkFn          park_         = nullptr;

// Browser upload session. Only touched on the async_tcp task.
AsyncWebServerRequest* httpReq_     = nullptr;   // the request that owns the Update session
AsyncWebServerRequest* okReq_       = nullptr;   // the request whose image was committed
int                    httpCmd_     = U_FLASH;
uint32_t               lastChunkAt_ = 0;

const char* targetName(int cmd) { return cmd == U_FLASH ? "firmware" : "filesystem"; }

void restartCallback(void*) { esp_restart(); }

void park() {
  if (park_) park_();
}

// Drop the browser upload that owns the Update session (connection lost, stalled).
void dropHttpUpload(const char* why) {
  if (httpReq_ == nullptr) return;
  log_w("ota: %s upload dropped: %s", targetName(httpCmd_), why);
  Update.abort();
  if (httpCmd_ == U_SPIFFS) LittleFS.begin(true);   // get the sounds back
  httpReq_    = nullptr;
  inProgress_ = false;
}

// Shared upload handler for /update (U_FLASH) and /updatefs (U_SPIFFS).
void handleUpload(AsyncWebServerRequest* req, const String& filename, size_t index, uint8_t* data,
                  size_t len, bool final, int cmd) {
  const uint32_t now = millis();
  if (index == 0) {
    if (guard_ && !guard_(req)) {
      // Not logged in or not sent by the panel page. Nothing is written; the middlewares
      // answer 401 / 403 once the body has been received.
      log_w("ota: %s upload refused (not authorised)", targetName(cmd));
      return;
    }
    if (httpReq_ != nullptr && httpReq_ != req && elapsed(now, lastChunkAt_) >= UPLOAD_STALE_MS) {
      dropHttpUpload("stalled");
    }
    if (inProgress_ || httpReq_ != nullptr) {
      log_w("ota: %s upload refused, another update is running", targetName(cmd));
      return;
    }
    if (Update.isRunning()) Update.abort();   // never append to a session somebody left open

    httpReq_     = req;
    httpCmd_     = cmd;
    okReq_       = nullptr;
    lastChunkAt_ = now;
    inProgress_  = true;
    // A connection that dies in the middle never delivers the final chunk: close the session
    // there, or the next upload would be appended to this one.
    req->onDisconnect([req]() {
      if (httpReq_ == req) dropHttpUpload("connection lost");
    });
    park();
    log_i("ota: %s upload '%s' started", targetName(cmd), filename.c_str());
    if (cmd == U_SPIFFS) LittleFS.end();   // the image replaces the mounted partition
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, cmd)) {
      log_e("ota: begin failed: %s", Update.errorString());
      if (cmd == U_SPIFFS) LittleFS.begin(true);
      httpReq_    = nullptr;
      inProgress_ = false;
      return;
    }
  }
  if (httpReq_ != req) return;   // refused, failed or dropped: ignore the rest of the body

  lastChunkAt_ = now;
  if (Update.isRunning() && len > 0) {
    if (Update.write(data, len) != len) log_e("ota: write failed: %s", Update.errorString());
  }
  if (final) {
    if (Update.isRunning() && Update.end(true)) {
      okReq_ = req;
      log_i("ota: %s upload complete, %u bytes", targetName(cmd), (unsigned)(index + len));
    } else {
      log_e("ota: %s upload failed: %s", targetName(cmd), Update.errorString());
      Update.abort();
      if (cmd == U_SPIFFS) LittleFS.begin(true);   // get the sounds back if the image was bad
    }
    httpReq_    = nullptr;
    inProgress_ = false;
  }
}

// Runs after the last upload chunk: answer, then reboot into the new image.
void finishUpload(AsyncWebServerRequest* req) {
  const bool ok = okReq_ == req;
  const char* msg = "OK";
  if (!ok) {
    if (inProgress_ && httpReq_ != req) msg = MSG_BUSY;
    else if (Update.hasError())         msg = Update.errorString();
    else                                msg = MSG_NO_FILE;
  }
  if (ok) okReq_ = nullptr;
  AsyncWebServerResponse* r = req->beginResponse(ok ? 200 : 500, "text/plain; charset=utf-8", msg);
  r->addHeader("Connection", "close");
  req->send(r);
  if (ok) otaScheduleRestart(HTTP_RESTART_DELAY_MS);
}
}  // namespace

void otaBegin(const char* hostname) {
  ArduinoOTA.setHostname(hostname);
  ArduinoOTA.setPort(OTA_PORT);
  ArduinoOTA.setPassword(devicePassword());
  ArduinoOTA.setMdnsEnabled(false);       // WifiManager owns mDNS and announces _arduino._tcp itself
  ArduinoOTA.setRebootOnSuccess(true);
  ArduinoOTA.onStart([]() {
    inProgress_ = true;
    lastPct_    = 0;
    park();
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

void otaAttachHttp(AsyncWebServer& server, OtaGuardFn allowed) {
  guard_ = allowed;
  server.on("/update", HTTP_POST, finishUpload,
            [](AsyncWebServerRequest* req, const String& filename, size_t index, uint8_t* data, size_t len, bool final) {
              handleUpload(req, filename, index, data, len, final, U_FLASH);
            });
  server.on("/updatefs", HTTP_POST, finishUpload,
            [](AsyncWebServerRequest* req, const String& filename, size_t index, uint8_t* data, size_t len, bool final) {
              handleUpload(req, filename, index, data, len, final, U_SPIFFS);
            });
}

void otaSetParkHook(OtaParkFn parkFn) {
  park_ = parkFn;
}

bool otaInProgress() {
  return inProgress_;
}

void otaScheduleRestart(uint32_t delayMs) {
  park();   // never reboot in the middle of a maneuver: the next boot calibrates where it stands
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
