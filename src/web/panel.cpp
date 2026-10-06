// Troll Bot — the web panel: ESPAsyncWebServer on port 80, the embedded page and the JSON API.
//
// Every handler runs on the async_tcp task. It reads telemetryShare / sensors.snapshot(), posts
// Commands to the brain and pokes the thread-safe entry points of audio / motion / wifi.
// Anything that blocks (cliff / touch calibration) is handed to the comms
// task through commsPostJob() and answered with "queued".
//
// Access: every route, the page included, asks for HTTP digest authentication (user
// PANEL_USER, password devicePassword()). Every request that is not a GET must also carry the
// X-Troll header, which a page from another site cannot add without a CORS preflight that
// this server never approves; that closes cross-site POSTs from the owner's own browser.
#include "panel.h"
#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <strings.h>
#include <memory>
#include "settings_store.h"
#include "wifi_mgr.h"
#include "ota.h"
#include "comms.h"
#include "hal/sensors.h"
#include "hal/audio.h"
#include "hal/motion.h"
#include "hal/event_bus.h"
#include "hal/selftest.h"
#include "panel_html.h"

#ifndef TROLL_FW_VERSION
#define TROLL_FW_VERSION "dev"
#endif

namespace troll {

namespace {
constexpr uint16_t    HTTP_PORT        = 80;
constexpr size_t      MAX_BODY_BYTES   = 2048;
constexpr uint32_t    DRIVE_DEFAULT_MS = 300;
constexpr uint32_t    DRIVE_MIN_MS     = 20;
constexpr uint32_t    DRIVE_MAX_MS     = 3000;
constexpr uint32_t    REBOOT_DELAY_MS  = 200;
constexpr const char* JSON_MIME        = "application/json";
constexpr const char* HTML_MIME        = "text/html; charset=utf-8";
constexpr const char* MASK             = "***";
constexpr const char* AUTH_REALM       = "Troll Bot";
constexpr const char* CSRF_HEADER      = "X-Troll";
constexpr const char* MSG_UPDATING     = "Идёт обновление, робот стоит на месте";
#if HAS_WHEELS
constexpr const char* MSG_WHEELS_OFF   = "Колёса выключены в настройках";
#else
constexpr const char* MSG_WHEELS_OFF   = "У версии Lite нет колёс";
#endif
constexpr const char* MSG_NO_SELFTEST  = "Самопроверка недоступна";

// Result of the last calibration asked from the panel (it runs later, on the comms task):
// shown in the sensors tab. Static strings only.
const char* volatile calNote_ = "";

esp_timer_handle_t             driveTimer_ = nullptr;
AsyncAuthenticationMiddleware* auth_       = nullptr;
MotionController*              parkMotion_ = nullptr;

void driveStopCallback(void* arg) {
  static_cast<MotionController*>(arg)->stop();
}

// ---------------------------------------------------------------- responses

void sendJson(AsyncWebServerRequest* req, const JsonDocument& doc, int code = 200) {
  // Sized up front: ArduinoJson prints byte by byte and the stream would otherwise regrow
  // its buffer (allocate, copy, free) for every byte past the default 1460.
  AsyncResponseStream* s = req->beginResponseStream(JSON_MIME, measureJson(doc) + 1);
  s->setCode(code);
  s->addHeader("Cache-Control", "no-store");
  serializeJson(doc, *s);
  req->send(s);
}

void sendOk(AsyncWebServerRequest* req, const char* msg = "Готово") {
  JsonDocument d;
  d["ok"]  = true;
  d["msg"] = msg;
  sendJson(req, d);
}

void sendErr(AsyncWebServerRequest* req, int code, const char* msg) {
  JsonDocument d;
  d["ok"]  = false;
  d["msg"] = msg;
  sendJson(req, d, code);
}

// ---------------------------------------------------------------- request bodies
// Chunks land in request->_tempObject (a calloc'ed, null-terminated buffer the request frees
// in its destructor, which is why it is not a C++ object). Parsed once the request completes.

void collectBody(AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
  if (total == 0 || total > MAX_BODY_BYTES) return;   // too big: the handler sees an empty body
  if (index == 0 && req->_tempObject == nullptr) req->_tempObject = calloc(total + 1, 1);
  if (req->_tempObject == nullptr || index + len > total) return;
  memcpy(static_cast<uint8_t*>(req->_tempObject) + index, data, len);
}

// An absent body counts as "{}": several routes take no arguments.
bool parseBody(AsyncWebServerRequest* req, JsonDocument& doc) {
  if (req->_tempObject == nullptr) {
    doc.to<JsonObject>();
    return true;
  }
  return deserializeJson(doc, static_cast<const char*>(req->_tempObject)) == DeserializationError::Ok;
}

// ---------------------------------------------------------------- small helpers

void copyStr(char* dst, size_t cap, JsonVariantConst v) {
  const char* s = v.as<const char*>();
  if (s == nullptr) return;
  strncpy(dst, s, cap - 1);
  dst[cap - 1] = 0;
}

template <typename T>
void takeInt(JsonVariantConst v, T& out, long lo, long hi) {
  if (v.isNull() || !v.is<long>()) return;
  long x = v.as<long>();
  if (x < lo) x = lo;
  if (x > hi) x = hi;
  out = (T)x;
}

void takeBool(JsonVariantConst v, bool& out) {
  if (v.isNull()) return;
  out = v.as<bool>();
}

bool postCommand(CmdId id, int32_t arg = 0, const char* text = nullptr) {
  Command c;
  c.id  = id;
  c.arg = arg;
  if (text) {
    strncpy(c.text, text, sizeof(c.text) - 1);
    c.text[sizeof(c.text) - 1] = 0;
  }
  return commands.post(c);
}

// ---------------------------------------------------------------- access control

bool fromPanelPage(AsyncWebServerRequest* req) {
  const WebRequestMethod m = req->method();
  if (m == AsyncWebRequestMethod::HTTP_GET || m == AsyncWebRequestMethod::HTTP_HEAD) return true;
  return req->hasHeader(CSRF_HEADER);
}

// For the OTA upload callback, which the server runs before the middlewares.
bool uploadAllowed(AsyncWebServerRequest* req) {
  return fromPanelPage(req) && (auth_ == nullptr || auth_->allowed(req));
}

// Before flash is written and before a restart: wheels stopped, prank stopped, brain asleep.
// Any task; nothing here blocks.
void parkBody() {
  if (driveTimer_) esp_timer_stop(driveTimer_);
  if (parkMotion_) parkMotion_->stop();
  postCommand(CmdId::StopPrank);
  postCommand(CmdId::Sleep);
}

// Expression by number or by its English name from expressionName().
int32_t expressionIndex(JsonVariantConst v) {
  if (v.is<long>()) {
    const long i = v.as<long>();
    return (i >= 0 && i < (long)Expression::_Count) ? (int32_t)i : -1;
  }
  const char* s = v.as<const char*>();
  if (s == nullptr) return -1;
  for (uint8_t i = 0; i < (uint8_t)Expression::_Count; i++) {
    if (strcasecmp(expressionName((Expression)i), s) == 0) return i;
  }
  return -1;
}

// Sound by number or by name; writes the canonical name for Command::text.
bool soundText(JsonVariantConst arg, JsonVariantConst text, char* out, size_t cap) {
  Sound s = Sound::None;
  if (text.is<const char*>() && text.as<const char*>()[0]) s = soundFromName(text.as<const char*>());
  else if (arg.is<long>()) {
    const long i = arg.as<long>();
    if (i > 0 && i < (long)Sound::_Count) s = (Sound)i;
  }
  if (s == Sound::None) return false;
  strncpy(out, soundName(s), cap - 1);
  out[cap - 1] = 0;
  return true;
}

void settingsToJson(const Settings& s, JsonDocument& d) {
  d["toxicity"]          = s.toxicity;
  d["quietEnabled"]      = s.quietEnabled;
  d["quietFrom"]         = s.quietFrom;
  d["quietTo"]           = s.quietTo;
  d["soundEnabled"]      = s.soundEnabled;
  d["volume"]            = s.volume;
  d["wheelsEnabled"]     = s.wheelsEnabled;
  d["packNewYear"]       = s.packNewYear;
  d["filmMode"]          = s.filmMode;
  d["honeymoonMin"]      = s.honeymoonMin;
  d["sleepAfterMin"]     = s.sleepAfterMin;
  d["deepSleepAfterMin"] = s.deepSleepAfterMin;
  JsonArray c = d["cliffThreshold"].to<JsonArray>();
  for (int i = 0; i < CLIFF_COUNT; i++) c.add(s.cliffThreshold[i]);
  d["touchThresholdPct"] = s.touchThresholdPct;
  d["tzOffsetHours"]     = s.tzOffsetHours;
  d["hostname"]          = s.hostname;
  d["wifiSsid"]          = s.wifiSsid;
  d["wifiPass"]          = s.wifiPass[0] ? MASK : "";
  d["variant"]           = TROLL_VARIANT_NAME;
}
}  // namespace

// ================================================================== WebPanel

void WebPanel::begin(Settings& cfg, SensorHub& sensors, WifiManager& wifi, AudioEngine& audio,
                     MotionController& motion, NvsStore& store) {
  cfg_     = &cfg;
  sensors_ = &sensors;
  wifi_    = &wifi;
  audio_   = &audio;
  motion_  = &motion;
  store_   = &store;

  if (driveTimer_ == nullptr) {
    esp_timer_create_args_t args = {};
    args.callback        = driveStopCallback;
    args.arg             = motion_;
    args.dispatch_method = ESP_TIMER_TASK;
    args.name            = "drivestop";
    if (esp_timer_create(&args, &driveTimer_) != ESP_OK) log_e("panel: drive timer failed");
  }

  parkMotion_ = motion_;
  otaSetParkHook(parkBody);

  if (server_ != nullptr) return;
  server_ = new AsyncWebServer(HTTP_PORT);
  AsyncWebServer& s = *server_;

  // ---------------------------------------------------------------- access control
  s.addMiddleware([](AsyncWebServerRequest* req, ArMiddlewareNext next) {
    if (!fromPanelPage(req)) {
      sendErr(req, 403, "Запрос не со страницы панели");
      return;
    }
    next();
  });
  auth_ = new AsyncAuthenticationMiddleware();
  auth_->setUsername(PANEL_USER);
  auth_->setPassword(devicePassword());
  auth_->setRealm(AUTH_REALM);
  auth_->setAuthFailureMessage("<meta charset=\"utf-8\">Нужен пароль робота. Логин troll, пароль показан на экране робота и в журнале по USB.");
  auth_->setAuthType(AsyncAuthType::AUTH_DIGEST);
  auth_->generateHash();
  s.addMiddleware(auth_);

  // ---------------------------------------------------------------- page
  s.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
    AsyncWebServerResponse* r = req->beginResponse(200, HTML_MIME, (const uint8_t*)PANEL_HTML, sizeof(PANEL_HTML) - 1);
    r->addHeader("Cache-Control", "no-cache");
    req->send(r);
  });

  // ---------------------------------------------------------------- GET /api/state
  s.on("/api/state", HTTP_GET, [this](AsyncWebServerRequest* req) {
    std::unique_ptr<Telemetry> t(new Telemetry);   // ~2 KB: keep it off the async_tcp stack
    telemetryShare.read(*t);
    const SensorSnapshot snap = sensors_->snapshot();

    JsonDocument d;
    d["state"]        = stateName(t->state);
    JsonObject m      = d["mood"].to<JsonObject>();
    m["boredom"]      = t->mood.boredom;
    m["grudge"]       = t->mood.grudge;
    m["boldness"]     = t->mood.boldness;
    m["fatigue"]      = t->mood.fatigue;
    d["currentPrank"] = t->currentPrank;
    d["nextPrankInMs"] = t->nextPrankInMs;
    d["uptimeMs"]     = t->uptimeMs;
    d["ownerHere"]    = t->ownerHere;
    d["quietHours"]   = t->quietHours;
    d["honeymoon"]    = t->honeymoon;
    d["filmMode"]     = cfg_->filmMode;
    d["toxicity"]     = cfg_->toxicity;
    d["variant"]      = TROLL_VARIANT_NAME;
    d["packNewYear"]  = cfg_->packNewYear;
    JsonArray pr = d["pranks"].to<JsonArray>();
    const uint8_t n = t->prankCount < 24 ? t->prankCount : 24;
    for (uint8_t i = 0; i < n; i++) {
      const PrankStat& p = t->pranks[i];
      JsonObject o   = pr.add<JsonObject>();
      o["name"]      = p.name;
      o["title"]     = p.title;
      o["learned"]   = p.learned;
      o["runs"]      = p.runs;
      o["reactions"] = p.reactions;
      o["lastRun"]   = p.lastRun;
      o["available"] = p.available;
    }
    JsonObject w  = d["wifi"].to<JsonObject>();
    w["up"]       = wifi_->connected();
    w["ap"]       = wifi_->apMode();
    w["ip"]       = wifi_->ip();
    w["apSsid"]   = wifi_->apSsid();
    w["rssi"]     = wifi_->connected() ? (int)WiFi.RSSI() : 0;
    JsonObject tm = d["time"].to<JsonObject>();
    tm["valid"]   = wifi_->timeValid();
    tm["hour"]    = wifi_->localHour();
    JsonObject b  = d["battery"].to<JsonObject>();
    b["present"]  = sensors_->batteryPresent();
    b["vbat"]     = snap.vbat;
    b["pct"]      = snap.battPct;
    b["charging"] = snap.charging;
    d["ota"]      = otaInProgress();
    d["fw"]       = TROLL_FW_VERSION;
    d["heap"]     = ESP.getFreeHeap();
    d["psram"]    = ESP.getFreePsram();
    sendJson(req, d);
  });

  // ---------------------------------------------------------------- GET /api/sensors
  s.on("/api/sensors", HTTP_GET, [this](AsyncWebServerRequest* req) {
    const SensorSnapshot v = sensors_->snapshot();
    JsonDocument d;
    d["ax"] = v.ax; d["ay"] = v.ay; d["az"] = v.az;
    d["gx"] = v.gx; d["gy"] = v.gy; d["gz"] = v.gz;
    d["heading"] = v.heading; d["pitch"] = v.pitch; d["roll"] = v.roll;
    d["still"] = v.still; d["freeFall"] = v.freeFall; d["flipped"] = v.flipped;
    d["lifted"] = v.lifted; d["shaking"] = v.shaking;
    d["tofMm"] = v.tofMm; d["objectAhead"] = v.objectAhead;
    JsonArray cliff = d["cliff"].to<JsonArray>();
    JsonArray cliffRaw = d["cliffRaw"].to<JsonArray>();
    for (int i = 0; i < CLIFF_COUNT; i++) { cliff.add(v.cliff[i]); cliffRaw.add(v.cliffRaw[i]); }
    JsonArray touch = d["touch"].to<JsonArray>();
    JsonArray touchRaw = d["touchRaw"].to<JsonArray>();
    JsonArray touchSince = d["touchSince"].to<JsonArray>();
    for (int i = 0; i < TOUCH_COUNT; i++) { touch.add(v.touch[i]); touchRaw.add(v.touchRaw[i]); touchSince.add(v.touchSince[i]); }
    d["micEnvelope"] = v.micEnvelope; d["micPeak"] = v.micPeak; d["talking"] = v.talking;
    d["radarOk"] = v.radarOk; d["ownerPresent"] = v.ownerPresent; d["ownerMoving"] = v.ownerMoving;
    d["ownerDistCm"] = v.ownerDistCm; d["ownerEnergy"] = v.ownerEnergy;
    d["vbat"] = v.vbat; d["battPct"] = v.battPct; d["charging"] = v.charging;
    d["fakeButton"] = v.fakeButton; d["motorsBusy"] = v.motorsBusy;
    d["imuOk"] = sensors_->imuOk(); d["tofOk"] = sensors_->tofOk();
    JsonArray thrNow = d["cliffThresholdNow"].to<JsonArray>();
    for (int i = 0; i < CLIFF_COUNT; i++) thrNow.add(sensors_->cliffThresholdNow(i));
    d["cliffFault"] = sensors_->cliffFault();
    d["batteryPresent"] = sensors_->batteryPresent();
    d["calNote"] = calNote_;
    d["t"] = v.t;
    sendJson(req, d);
  });

  // ---------------------------------------------------------------- GET /api/settings
  s.on("/api/settings", HTTP_GET, [this](AsyncWebServerRequest* req) {
    JsonDocument d;
    settingsToJson(*cfg_, d);
    d["wifiConnected"] = wifi_->connected();
    d["ip"]            = wifi_->ip();
    d["apSsid"]        = wifi_->apSsid();
    d["fw"]            = TROLL_FW_VERSION;
    sendJson(req, d);
  });

  // ---------------------------------------------------------------- POST /api/settings
  s.on("/api/settings", HTTP_POST, [this](AsyncWebServerRequest* req) {
    JsonDocument d;
    if (!parseBody(req, d)) { sendErr(req, 400, "Плохой JSON"); return; }
    Settings& c = *cfg_;

    char oldSsid[sizeof(c.wifiSsid)], oldPass[sizeof(c.wifiPass)], oldHost[sizeof(c.hostname)];
    memcpy(oldSsid, c.wifiSsid, sizeof(oldSsid));
    memcpy(oldPass, c.wifiPass, sizeof(oldPass));
    memcpy(oldHost, c.hostname, sizeof(oldHost));

    takeInt(d["toxicity"], c.toxicity, 0, 3);
    takeBool(d["quietEnabled"], c.quietEnabled);
    takeInt(d["quietFrom"], c.quietFrom, 0, 23);
    takeInt(d["quietTo"], c.quietTo, 0, 23);
    takeBool(d["soundEnabled"], c.soundEnabled);
    if (d["volume"].is<float>()) c.volume = clampf(d["volume"].as<float>(), 0.f, 1.f);
#if HAS_WHEELS
    takeBool(d["wheelsEnabled"], c.wheelsEnabled);
#else
    c.wheelsEnabled = false;                   // Lite: there is nothing to switch on
#endif
    takeBool(d["packNewYear"], c.packNewYear);
    takeBool(d["filmMode"], c.filmMode);
    takeInt(d["honeymoonMin"], c.honeymoonMin, 0, 600);
    takeInt(d["sleepAfterMin"], c.sleepAfterMin, 1, 1440);
    takeInt(d["deepSleepAfterMin"], c.deepSleepAfterMin, 0, 10080);
    JsonArrayConst cl = d["cliffThreshold"].as<JsonArrayConst>();
    if (!cl.isNull()) {
      int i = 0;
      for (JsonVariantConst v : cl) {
        if (i >= CLIFF_COUNT) break;
        takeInt(v, c.cliffThreshold[i], 0, 4095);
        i++;
      }
    }
    takeInt(d["touchThresholdPct"], c.touchThresholdPct, 101, 300);
    takeInt(d["tzOffsetHours"], c.tzOffsetHours, -12, 14);
    if (d["hostname"].is<const char*>() && d["hostname"].as<const char*>()[0]) copyStr(c.hostname, sizeof(c.hostname), d["hostname"]);

    // Credentials: an empty string never erases anything (a form that failed to load sends
    // empty fields). Erasing is explicit: "wifiForget".
    const char* ssid = d["wifiSsid"].as<const char*>();
    const char* pass = d["wifiPass"].as<const char*>();
    if (d["wifiForget"] | false) {
      c.wifiSsid[0] = 0;
      c.wifiPass[0] = 0;
    } else {
      const bool newSsid = ssid != nullptr && ssid[0] != 0 && strcmp(ssid, c.wifiSsid) != 0;
      // An empty password is taken only together with a new network name (an open network).
      if (pass != nullptr && strcmp(pass, MASK) != 0 && (pass[0] != 0 || newSsid)) copyStr(c.wifiPass, sizeof(c.wifiPass), d["wifiPass"]);
      if (newSsid) copyStr(c.wifiSsid, sizeof(c.wifiSsid), d["wifiSsid"]);
    }

    // Apply live what the other modules cache.
    if (!d["soundEnabled"].isNull()) audio_->setEnabled(c.soundEnabled);
    if (!d["volume"].isNull())       audio_->setVolume(c.volume);
    if (!d["filmMode"].isNull())     postCommand(CmdId::FilmMode, c.filmMode ? 1 : 0);
    if (!d["wheelsEnabled"].isNull()) motion_->setWheelsEnabled(c.wheelsEnabled);
    // Touch and cliff thresholds: the sensor task picks the changed values up by itself within
    // one tick (a cliff threshold of 0 returns that sensor to automatic calibration).
    const bool saved = saveSettings(c);
    const bool wifiChanged = strcmp(oldSsid, c.wifiSsid) != 0 || strcmp(oldPass, c.wifiPass) != 0;
    const bool hostChanged = strcmp(oldHost, c.hostname) != 0;

    String msg;
    if (!saved) {
      msg = "Не удалось записать в память";
    } else {
      msg = wifiChanged ? "Сохранено, переключаю Wi-Fi" : "Сохранено";
      // mDNS and OTA announce the name they were started with.
      if (hostChanged) msg += ". Новое имя в сети заработает после перезагрузки";
    }
    JsonDocument out;
    settingsToJson(c, out);
    out["ok"]  = saved;
    out["msg"] = msg;
    sendJson(req, out);
    if (wifiChanged) wifi_->reconnect(c.wifiSsid, c.wifiPass);
  }, nullptr, collectBody);

  // ---------------------------------------------------------------- pranks
  s.on("/api/prank/run", HTTP_POST, [this](AsyncWebServerRequest* req) {
    JsonDocument d;
    if (!parseBody(req, d) || !d["name"].is<const char*>() || !d["name"].as<const char*>()[0]) {
      sendErr(req, 400, "Нужно имя проказы");
      return;
    }
    if (otaInProgress()) { sendErr(req, 409, MSG_UPDATING); return; }
    if (!cfg_->wheelsEnabled) {
      // The brain refuses a driving prank silently while the wheels are off: say why.
      std::unique_ptr<Telemetry> t(new Telemetry);
      telemetryShare.read(*t);
      const char* name = d["name"].as<const char*>();
      const uint8_t n = t->prankCount < MAX_PRANKS ? t->prankCount : MAX_PRANKS;
      for (uint8_t i = 0; i < n; i++) {
        if (t->pranks[i].wheels && strcmp(t->pranks[i].name, name) == 0) {
          sendErr(req, 409, MSG_WHEELS_OFF);
          return;
        }
      }
    }
    if (postCommand(CmdId::ForcePrank, 0, d["name"].as<const char*>())) sendOk(req, "Запускаю");
    else sendErr(req, 503, "Мозг занят, попробуй ещё раз");
  }, nullptr, collectBody);

  s.on("/api/prank/stop", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (postCommand(CmdId::StopPrank)) sendOk(req, "Останавливаю");
    else sendErr(req, 503, "Мозг занят, попробуй ещё раз");
  }, nullptr, collectBody);

  // ---------------------------------------------------------------- POST /api/cmd
  s.on("/api/cmd", HTTP_POST, [this](AsyncWebServerRequest* req) {
    JsonDocument d;
    if (!parseBody(req, d) || !d["id"].is<const char*>()) { sendErr(req, 400, "Нужен id команды"); return; }
    const char* id = d["id"].as<const char*>();
    JsonVariantConst arg = d["arg"];
    JsonVariantConst text = d["text"];
    Command c;

    if (strcmp(id, "express") == 0) {
      const int32_t i = expressionIndex(arg);
      if (i < 0) { sendErr(req, 400, "Нет такого выражения"); return; }
      c.id = CmdId::Express; c.arg = i;
    } else if (strcmp(id, "gesture") == 0) {
      const long i = arg.is<long>() ? arg.as<long>() : -1;
      if (i < 0 || i >= (long)Gesture::_Count) { sendErr(req, 400, "Нет такого жеста"); return; }
      c.id = CmdId::Gesture; c.arg = (int32_t)i;
    } else if (strcmp(id, "maneuver") == 0) {
      const long i = arg.is<long>() ? arg.as<long>() : -1;
      if (i < 0 || i >= (long)Maneuver::_Count) { sendErr(req, 400, "Нет такого манёвра"); return; }
      if (!cfg_->wheelsEnabled && i != (long)Maneuver::Stop) { sendErr(req, 409, MSG_WHEELS_OFF); return; }
      if (otaInProgress() && i != (long)Maneuver::Stop) { sendErr(req, 409, MSG_UPDATING); return; }
      c.id = CmdId::Maneuver; c.arg = (int32_t)i;
      if (text.is<const char*>()) copyStr(c.text, sizeof(c.text), text);
      else if (d["param"].is<float>()) snprintf(c.text, sizeof(c.text), "%g", d["param"].as<float>());
    } else if (strcmp(id, "say") == 0) {
      if (!soundText(arg, text, c.text, sizeof(c.text))) { sendErr(req, 400, "Нет такого звука"); return; }
      c.id = CmdId::Say;
    } else if (strcmp(id, "sleep") == 0) {
      c.id = CmdId::Sleep;
    } else if (strcmp(id, "wake") == 0) {
      c.id = CmdId::Wake;
    } else if (strcmp(id, "reset_mood") == 0) {
      c.id = CmdId::ResetMood;
    } else if (strcmp(id, "reset_learning") == 0) {
      store_->clear();          // NVS first, then the brain drops its in-memory weights
      c.id = CmdId::ResetLearning;
    } else if (strcmp(id, "film") == 0) {
      const bool on = arg.as<bool>();
      cfg_->filmMode = on;
      c.id = CmdId::FilmMode; c.arg = on ? 1 : 0;
    } else if (strcmp(id, "provoke") == 0) {
      const long i = arg.is<long>() ? arg.as<long>() : -1;
      if (i <= 0 || i >= (long)Ev::_Count) { sendErr(req, 400, "Нет такого события"); return; }
      c.id = CmdId::Provoke; c.arg = (int32_t)i;
    } else if (strcmp(id, "stop") == 0) {
      c.id = CmdId::StopPrank;
    } else {
      sendErr(req, 400, "Неизвестная команда");
      return;
    }
    if (commands.post(c)) sendOk(req);
    else sendErr(req, 503, "Мозг занят, попробуй ещё раз");
  }, nullptr, collectBody);

  // ---------------------------------------------------------------- POST /api/drive
  s.on("/api/drive", HTTP_POST, [this](AsyncWebServerRequest* req) {
    JsonDocument d;
    if (!parseBody(req, d)) { sendErr(req, 400, "Плохой JSON"); return; }
    const float l = clampf(d["l"] | 0.0f, -1.f, 1.f);
    const float r = clampf(d["r"] | 0.0f, -1.f, 1.f);
    uint32_t ms = d["ms"] | DRIVE_DEFAULT_MS;
    if (ms < DRIVE_MIN_MS) ms = DRIVE_MIN_MS;
    if (ms > DRIVE_MAX_MS) ms = DRIVE_MAX_MS;
    if (l == 0.f && r == 0.f) {
      if (driveTimer_) esp_timer_stop(driveTimer_);
      motion_->stop();
      sendOk(req, "Стоп");
      return;
    }
    if (!cfg_->wheelsEnabled) { sendErr(req, 409, MSG_WHEELS_OFF); return; }
    if (otaInProgress()) { sendErr(req, 409, MSG_UPDATING); return; }
    motion_->drive(l, r);
    if (driveTimer_) {
      esp_timer_stop(driveTimer_);
      esp_timer_start_once(driveTimer_, (uint64_t)ms * 1000ULL);
    }
    sendOk(req, "Еду");
  }, nullptr, collectBody);

  // ---------------------------------------------------------------- calibration (blocking → comms task)
  s.on("/api/calibrate/cliff", HTTP_POST, [this](AsyncWebServerRequest* req) {
    const bool queued = commsPostJob([](void* p) {
      WebPanel* self = static_cast<WebPanel*>(p);
      if (!self->sensors_->calibrateCliff()) {
        calNote_ = "край: отказ, робот едет или датчики заняты";
        return;
      }
      calNote_ = self->sensors_->cliff().allCalibrated()
                     ? "край: готово"
                     : "край: не принято, под датчиком не стол (пустота или тёмная поверхность)";
      saveSettings(*self->cfg_);   // the sensor hub wrote the new thresholds into cfg
      log_i("panel: cliff thresholds %u %u %u", self->cfg_->cliffThreshold[0], self->cfg_->cliffThreshold[1], self->cfg_->cliffThreshold[2]);
    }, this);
    if (queued) sendOk(req, "Калибрую край, не трогай робота");
    else sendErr(req, 503, "Занято, попробуй ещё раз");
  }, nullptr, collectBody);

  s.on("/api/calibrate/touch", HTTP_POST, [this](AsyncWebServerRequest* req) {
    const bool queued = commsPostJob([](void* p) {
      calNote_ = static_cast<WebPanel*>(p)->sensors_->recalibrateTouch()
                     ? "касание: готово"
                     : "касание: отказ, робот едет или датчики заняты";
    }, this);
    if (queued) sendOk(req, "Калибрую касание, руки прочь");
    else sendErr(req, 503, "Занято, попробуй ещё раз");
  }, nullptr, collectBody);

  s.on("/api/heading/reset", HTTP_POST, [this](AsyncWebServerRequest* req) {
    sensors_->resetHeading();
    sendOk(req, "Запомнил, где хозяин");
  }, nullptr, collectBody);

  // ---------------------------------------------------------------- GET /api/sounds
  s.on("/api/sounds", HTTP_GET, [this](AsyncWebServerRequest* req) {
    JsonDocument d;
    JsonArray a = d.to<JsonArray>();
    for (uint8_t i = 1; i < (uint8_t)Sound::_Count; i++) {
      JsonObject o = a.add<JsonObject>();
      o["id"]   = i;
      o["name"] = soundName((Sound)i);
      o["wav"]  = audio_->hasWav((Sound)i);
    }
    sendJson(req, d);
  });

  // ---------------------------------------------------------------- self-test
  // The test runs in its own task; both handlers only start it or copy its results.
  s.on("/api/selftest/result", HTTP_GET, [this](AsyncWebServerRequest* req) {
    if (selftest_ == nullptr) { sendErr(req, 503, MSG_NO_SELFTEST); return; }
    std::unique_ptr<StReport> r(new StReport);
    if (!selftest_->report(*r)) { sendErr(req, 503, "Занято, попробуй ещё раз"); return; }
    JsonDocument d;
    d["ok"]       = true;
    d["running"]  = r->running;
    d["runId"]    = r->runId;
    d["current"]  = r->current >= 0 ? SelfTest::moduleName((StModule)r->current) : "";
    d["prompt"]   = r->prompt;
    d["promptRu"] = r->promptRu;
    d["aborted"]  = r->aborted;
    JsonArray a = d["results"].to<JsonArray>();
    for (uint8_t i = 0; i < (uint8_t)StModule::_Count; i++) {
      const StResult& x = r->results[i];
      if (x.verdict == StVerdict::None) continue;
      JsonObject o = a.add<JsonObject>();
      o["module"]  = SelfTest::moduleName((StModule)i);
      o["verdict"] = SelfTest::verdictName(x.verdict);
      o["detail"]  = x.detail;
      o["hint"]    = x.hint;
      o["hintRu"]  = x.hintRu;
    }
    JsonObject sum = d["summary"].to<JsonObject>();
    sum["pass"]  = r->pass;
    sum["fail"]  = r->fail;
    sum["skip"]  = r->skip;
    sum["check"] = r->check;
    sendJson(req, d);
  });

  s.on("/api/selftest", HTTP_GET, [this](AsyncWebServerRequest* req) {
    if (selftest_ == nullptr) { sendErr(req, 503, MSG_NO_SELFTEST); return; }
    uint32_t mask = 0;
    if (req->hasParam("module")) {
      String list = req->getParam("module")->value();
      int from = 0;
      while (from <= (int)list.length()) {
        int to = list.indexOf(',', from);
        if (to < 0) to = list.length();
        String name = list.substring(from, to);
        name.trim();
        from = to + 1;
        if (name.length() == 0) continue;
        if (name.equalsIgnoreCase("all")) { mask |= SelfTest::kDefault; continue; }
        const int m = SelfTest::moduleFromName(name.c_str());
        if (m < 0) { sendErr(req, 400, "Нет такого модуля"); return; }
        mask |= 1u << m;
      }
    }
    if (mask == 0) mask = SelfTest::kDefault;
    const bool force = req->hasParam("force") && req->getParam("force")->value() == "1";
    // The wheels move: that needs a request from the panel page, not a link somebody opened.
    if ((mask & SelfTest::kMotors) != 0 && !req->hasHeader(CSRF_HEADER)) {
      sendErr(req, 403, "Проверку моторов запускает только страница панели");
      return;
    }
    if (force && (mask & SelfTest::kMotors) == 0) { sendErr(req, 400, "force относится только к моторам"); return; }
    const SelfTest::Start st = selftest_->start(mask, force);
    switch (st) {
      case SelfTest::Start::Ok: {
        JsonDocument d;
        d["ok"]      = true;
        d["started"] = true;
        d["mask"]    = mask;
        d["msg"]     = "Проверяю, результаты появятся ниже";
        sendJson(req, d);
        break;
      }
      case SelfTest::Start::Busy:     sendErr(req, 409, "Проверка уже идёт"); break;
      case SelfTest::Start::Updating: sendErr(req, 409, MSG_UPDATING); break;
      default:                        sendErr(req, 503, MSG_NO_SELFTEST); break;
    }
  });

  // ---------------------------------------------------------------- POST /api/reboot
  s.on("/api/reboot", HTTP_POST, [](AsyncWebServerRequest* req) {
    sendOk(req, "Перезагружаюсь");
    otaScheduleRestart(REBOOT_DELAY_MS);
  }, nullptr, collectBody);

  // ---------------------------------------------------------------- OTA uploads, 404
  otaAttachHttp(s, uploadAllowed);
  s.onNotFound([](AsyncWebServerRequest* req) {
    sendErr(req, 404, "Нет такого адреса");
  });

  s.begin();
  log_i("panel: http server on port %u", HTTP_PORT);
}

}  // namespace troll
