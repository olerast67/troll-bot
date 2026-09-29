#pragma once
// Troll Bot — the web panel (ESPAsyncWebServer). One embedded HTML page (Russian UI) plus a
// JSON API. Film mode lives here: "run prank X now", play a sound, pull a face, drive.
//
//   GET  /                         panel page
//   GET  /api/state                telemetry (state, mood, current prank, next prank, pranks[])
//   GET  /api/sensors              SensorSnapshot as JSON
//   GET  /api/settings             Settings (secrets masked)
//   POST /api/settings             JSON body, partial update, saved to NVS
//   POST /api/prank/run            {"name":"cat_mug"}
//   POST /api/prank/stop
//   POST /api/cmd                  {"id":"express|gesture|maneuver|say|sleep|wake|reset_mood|reset_learning|film|provoke","arg":..,"text":".."}
//   POST /api/drive                {"l":0.5,"r":0.5,"ms":300}
//   POST /api/calibrate/cliff      robot on the desk
//   POST /api/calibrate/touch
//   POST /api/heading/reset        "the owner is where I am facing"
//   POST /api/hid/pair             {"ms":120000}
//   POST /api/telegram/test
//   GET  /api/sounds               list of Sound names + whether a wav exists
//   POST /api/reboot
//   POST /update, /updatefs        OTA (see ota.h)
//
// Every route asks for HTTP digest authentication: user PANEL_USER, password devicePassword()
// (settings_store.h). Every request other than GET must carry the header "X-Troll: 1".
// POST /api/settings never erases credentials with an empty string; {"wifiForget":true} and
// {"tgForget":true} do that explicitly.
#include <Arduino.h>
#include "config.h"
#include "core/types.h"

class AsyncWebServer;

namespace troll {

class SensorHub;
class WifiManager;
class BleHid;
class Telegram;
class AudioEngine;
class MotionController;
class NvsStore;

class WebPanel {
 public:
  void begin(Settings& cfg, SensorHub& sensors, WifiManager& wifi, BleHid& hid, Telegram& tg,
             AudioEngine& audio, MotionController& motion, NvsStore& store);

 private:
  AsyncWebServer*   server_ = nullptr;
  Settings*         cfg_ = nullptr;
  SensorHub*        sensors_ = nullptr;
  WifiManager*      wifi_ = nullptr;
  BleHid*           hid_ = nullptr;
  Telegram*         tg_ = nullptr;
  AudioEngine*      audio_ = nullptr;
  MotionController* motion_ = nullptr;
  NvsStore*         store_ = nullptr;
};

}  // namespace troll
