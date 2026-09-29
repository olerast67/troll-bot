#pragma once
// Troll Bot — NVS persistence: Settings blob + the brain's key/value store (IStore).
#include <Arduino.h>
#include <Preferences.h>
#include "config.h"
#include "core/types.h"
#include "core/robot_api.h"

namespace troll {

// Namespace "brain": learned prank weights, mood. Keys ≤ 15 chars.
class NvsStore : public IStore {
 public:
  bool begin();
  float   getF(const char* key, float def) override;
  void    putF(const char* key, float v) override;
  int32_t getI(const char* key, int32_t def) override;
  void    putI(const char* key, int32_t v) override;
  void    clear();                                   // "reset learning"
 private:
  Preferences prefs_;
  bool open_ = false;
};

// Namespace "cfg": the whole Settings struct as one blob, with a version byte. The layout is
// append-only: a blob from a firmware with fewer (or more) trailing fields still loads.
// Settings::filmMode is a session flag: it is stored as false and loaded as false.
bool loadSettings(Settings& s);        // false → defaults were kept
bool saveSettings(const Settings& s);
void resetSettings();

// The per-device secret: 10 characters, generated from the hardware RNG on the first call ever
// and kept in NVS (namespace "cfg"). It is the password of the TROLL-xxxx access point, of the
// web panel (user PANEL_USER) and of ArduinoOTA. Never returned by the HTTP API; the owner reads
// it from the robot's screen or from the serial log. The first call must come from setup()
// after the Wi-Fi radio is on (WifiManager::begin does that); later calls only read.
constexpr const char* PANEL_USER = "troll";
const char* devicePassword();

}  // namespace troll
