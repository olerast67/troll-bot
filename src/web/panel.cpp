// Troll Bot — the web panel: ESPAsyncWebServer on port 80, the embedded page and the JSON API.
//
// Every handler runs on the async_tcp task. It reads telemetryShare / sensors.snapshot(), posts
// Commands to the brain and pokes the thread-safe entry points of audio / motion / wifi / hid.
// Anything that blocks (cliff / touch calibration, a Telegram test send) is handed to the comms
// task through commsPostJob() and answered with "queued".
#include "panel.h"
#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <strings.h>
#include <memory>
#include "settings_store.h"
#include "wifi_mgr.h"
#include "ble_hid.h"
#include "telegram.h"
#include "ota.h"
#include "comms.h"
#include "hal/sensors.h"
#include "hal/audio.h"
#include "hal/motion.h"
#include "hal/event_bus.h"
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
constexpr uint32_t    PAIR_DEFAULT_MS  = 120000;
constexpr uint32_t    PAIR_MAX_MS      = 600000;
constexpr uint32_t    REBOOT_DELAY_MS  = 200;
constexpr const char* JSON_MIME        = "application/json";
constexpr const char* HTML_MIME        = "text/html; charset=utf-8";
constexpr const char* MASK             = "***";
constexpr const char* TG_TEST_TEXT     = "Проверка связи. Это твой робот. Да, тот самый.";

esp_timer_handle_t driveTimer_ = nullptr;

void driveStopCallback(void* arg) {
  static_cast<MotionController*>(arg)->stop();
}

// ---------------------------------------------------------------- responses

void sendJson(AsyncWebServerRequest* req, const JsonDocument& doc, int code = 200) {
  AsyncResponseStream* s = req->beginResponseStream(JSON_MIME);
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
  d["hidEnabled"]        = s.hidEnabled;
  d["telegramEnabled"]   = s.telegramEnabled;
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
  d["tgToken"]           = s.tgToken[0] ? MASK : "";
  d["tgChatId"]          = s.tgChatId;
}
}  // namespace

// ================================================================== WebPanel

void WebPanel::begin(Settings& cfg, SensorHub& sensors, WifiManager& wifi, BleHid& hid, Telegram& tg,
                     AudioEngine& audio, MotionController& motion, NvsStore& store) {
  cfg_     = &cfg;
  sensors_ = &sensors;
  wifi_    = &wifi;
  hid_     = &hid;
  tg_      = &tg;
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

  if (server_ != nullptr) return;
  server_ = new AsyncWebServer(HTTP_PORT);
  AsyncWebServer& s = *server_;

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
    JsonObject h  = d["hid"].to<JsonObject>();
    h["enabled"]  = hid_->enabled();
    h["connected"] = hid_->connected();
    h["pairing"]  = hid_->pairingOpen();
    JsonObject tg = d["telegram"].to<JsonObject>();
    tg["configured"] = tg_->configured();
    tg["sent"]    = tg_->sent();
    tg["failed"]  = tg_->failed();
    JsonObject tm = d["time"].to<JsonObject>();
    tm["valid"]   = wifi_->timeValid();
    tm["hour"]    = wifi_->localHour();
    JsonObject b  = d["battery"].to<JsonObject>();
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
    d["apPassword"]    = AP_PASSWORD;
    d["hidConnected"]  = hid_->connected();
    d["tgConfigured"]  = tg_->configured();
    d["fw"]            = TROLL_FW_VERSION;
    sendJson(req, d);
  });

  // ---------------------------------------------------------------- POST /api/settings
  s.on("/api/settings", HTTP_POST, [this](AsyncWebServerRequest* req) {
    JsonDocument d;
    if (!parseBody(req, d)) { sendErr(req, 400, "Плохой JSON"); return; }
    Settings& c = *cfg_;

    char oldSsid[sizeof(c.wifiSsid)], oldPass[sizeof(c.wifiPass)];
    memcpy(oldSsid, c.wifiSsid, sizeof(oldSsid));
    memcpy(oldPass, c.wifiPass, sizeof(oldPass));

    takeInt(d["toxicity"], c.toxicity, 0, 3);
    takeBool(d["quietEnabled"], c.quietEnabled);
    takeInt(d["quietFrom"], c.quietFrom, 0, 23);
    takeInt(d["quietTo"], c.quietTo, 0, 23);
    takeBool(d["soundEnabled"], c.soundEnabled);
    if (d["volume"].is<float>()) c.volume = clampf(d["volume"].as<float>(), 0.f, 1.f);
    takeBool(d["wheelsEnabled"], c.wheelsEnabled);
    takeBool(d["hidEnabled"], c.hidEnabled);
    takeBool(d["telegramEnabled"], c.telegramEnabled);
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
    copyStr(c.wifiSsid, sizeof(c.wifiSsid), d["wifiSsid"]);
    if (d["wifiPass"].is<const char*>() && strcmp(d["wifiPass"].as<const char*>(), MASK) != 0) copyStr(c.wifiPass, sizeof(c.wifiPass), d["wifiPass"]);
    if (d["tgToken"].is<const char*>() && strcmp(d["tgToken"].as<const char*>(), MASK) != 0) copyStr(c.tgToken, sizeof(c.tgToken), d["tgToken"]);
    copyStr(c.tgChatId, sizeof(c.tgChatId), d["tgChatId"]);

    // Apply live what the other modules cache.
    if (!d["soundEnabled"].isNull()) audio_->setEnabled(c.soundEnabled);
    if (!d["volume"].isNull())       audio_->setVolume(c.volume);
    if (!d["hidEnabled"].isNull())   hid_->setEnabled(c.hidEnabled);
    if (!d["filmMode"].isNull())     postCommand(CmdId::FilmMode, c.filmMode ? 1 : 0);
    const bool saved = saveSettings(c);
    const bool wifiChanged = strcmp(oldSsid, c.wifiSsid) != 0 || strcmp(oldPass, c.wifiPass) != 0;

    JsonDocument out;
    settingsToJson(c, out);
    out["ok"]  = saved;
    out["msg"] = !saved ? "Не удалось записать в память" : (wifiChanged ? "Сохранено, переключаю Wi-Fi" : "Сохранено");
    sendJson(req, out);
    if (wifiChanged) wifi_->reconnect(c.wifiSsid, c.wifiPass);
  }, nullptr, collectBody);

  // ---------------------------------------------------------------- pranks
  s.on("/api/prank/run", HTTP_POST, [](AsyncWebServerRequest* req) {
    JsonDocument d;
    if (!parseBody(req, d) || !d["name"].is<const char*>() || !d["name"].as<const char*>()[0]) {
      sendErr(req, 400, "Нужно имя проказы");
      return;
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
      if (!cfg_->wheelsEnabled && i != (long)Maneuver::Stop) { sendErr(req, 409, "Колёса выключены в настройках"); return; }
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
    if (!cfg_->wheelsEnabled) { sendErr(req, 409, "Колёса выключены в настройках"); return; }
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
      self->sensors_->calibrateCliff();
      saveSettings(*self->cfg_);   // the sensor hub wrote the new thresholds into cfg
      log_i("panel: cliff thresholds %u %u %u", self->cfg_->cliffThreshold[0], self->cfg_->cliffThreshold[1], self->cfg_->cliffThreshold[2]);
    }, this);
    if (queued) sendOk(req, "Калибрую край, не трогай робота");
    else sendErr(req, 503, "Занято, попробуй ещё раз");
  }, nullptr, collectBody);

  s.on("/api/calibrate/touch", HTTP_POST, [this](AsyncWebServerRequest* req) {
    const bool queued = commsPostJob([](void* p) {
      static_cast<WebPanel*>(p)->sensors_->recalibrateTouch();
    }, this);
    if (queued) sendOk(req, "Калибрую касание, руки прочь");
    else sendErr(req, 503, "Занято, попробуй ещё раз");
  }, nullptr, collectBody);

  s.on("/api/heading/reset", HTTP_POST, [this](AsyncWebServerRequest* req) {
    sensors_->resetHeading();
    sendOk(req, "Запомнил, где хозяин");
  }, nullptr, collectBody);

  // ---------------------------------------------------------------- BLE HID
  s.on("/api/hid/pair", HTTP_POST, [this](AsyncWebServerRequest* req) {
    JsonDocument d;
    parseBody(req, d);
    uint32_t ms = d["ms"] | PAIR_DEFAULT_MS;
    if (ms > PAIR_MAX_MS) ms = PAIR_MAX_MS;
    if (!cfg_->hidEnabled) {
      cfg_->hidEnabled = true;
      saveSettings(*cfg_);
    }
    hid_->setEnabled(true);
    hid_->allowPairing(ms);
    sendOk(req, "Ищи клавиатуру в Bluetooth");
  }, nullptr, collectBody);

  s.on("/api/hid/forget", HTTP_POST, [this](AsyncWebServerRequest* req) {
    hid_->forgetBonds();
    sendOk(req, "Сопряжения забыты");
  }, nullptr, collectBody);

  // ---------------------------------------------------------------- Telegram test (blocking → comms task)
  s.on("/api/telegram/test", HTTP_POST, [this](AsyncWebServerRequest* req) {
    if (!tg_->configured()) { sendErr(req, 409, "Telegram не настроен или выключен"); return; }
    if (!wifi_->connected()) { sendErr(req, 409, "Нет Wi-Fi"); return; }
    const bool queued = commsPostJob([](void* p) {
      Telegram* t = static_cast<Telegram*>(p);
      if (!t->sendNow(TG_TEST_TEXT)) log_w("panel: telegram test failed");
    }, tg_);
    if (queued) sendOk(req, "Отправляю, смотри в Telegram");
    else sendErr(req, 503, "Занято, попробуй ещё раз");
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

  // ---------------------------------------------------------------- POST /api/reboot
  s.on("/api/reboot", HTTP_POST, [](AsyncWebServerRequest* req) {
    sendOk(req, "Перезагружаюсь");
    otaScheduleRestart(REBOOT_DELAY_MS);
  }, nullptr, collectBody);

  // ---------------------------------------------------------------- OTA uploads, 404
  otaAttachHttp(s);
  s.onNotFound([](AsyncWebServerRequest* req) {
    sendErr(req, 404, "Нет такого адреса");
  });

  s.begin();
  log_i("panel: http server on port %u", HTTP_PORT);
}

}  // namespace troll
