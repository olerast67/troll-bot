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

// Namespace "cfg": the whole Settings struct as one blob, with a version byte.
bool loadSettings(Settings& s);        // false → defaults were kept
bool saveSettings(const Settings& s);
void resetSettings();

}  // namespace troll
