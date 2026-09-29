#pragma once
// Troll Bot — three capacitive pads on the ESP32-S3 touch peripheral (raw value rises on touch).
#include <Arduino.h>
#include "config.h"

namespace troll {

class TouchPads {
 public:
  void begin(uint16_t thresholdPct = TOUCH_THRESHOLD_PCT);
  void update(uint32_t now);                 // 100 Hz
  bool     pressed(uint8_t i) const { return i < TOUCH_COUNT && pressed_[i]; }
  uint32_t since(uint8_t i) const { return i < TOUCH_COUNT ? since_[i] : 0; }   // 0 = not pressed
  uint32_t raw(uint8_t i) const { return i < TOUCH_COUNT ? raw_[i] : 0; }
  uint32_t baseline(uint8_t i) const { return i < TOUCH_COUNT ? (uint32_t)base_[i] : 0; }
  void     recalibrate();                    // blocking ~100 ms, hands off the robot
  // Takes effect at once. Values of 100 and below are ignored (the pad would always be "touched").
  void     setThresholdPct(uint16_t pct);
  uint16_t thresholdPct() const { return pct_; }
  // Configure the head pad as a deep-sleep wake source.
  void     enableWakeOnHead();
  // The threshold the pads work with right now (the user's setting), for whoever arms the
  // deep-sleep wake without access to the TouchPads object (Power).
  static uint16_t wakeThresholdPct() { return activePct_; }
  // For a boot that goes back to sleep before the pads are started (timer wake probe).
  static void     setWakeThresholdPct(uint16_t pct) { if (pct > 100) activePct_ = pct; }

  static const uint8_t pins[TOUCH_COUNT];    // HEAD, BACK, NOSE

 private:
  static uint16_t activePct_;
  uint16_t pct_ = TOUCH_THRESHOLD_PCT;
  float    base_[TOUCH_COUNT] = {0, 0, 0};
  uint32_t raw_[TOUCH_COUNT] = {0, 0, 0};
  bool     pressed_[TOUCH_COUNT] = {false, false, false};
  bool     rawState_[TOUCH_COUNT] = {false, false, false};
  uint32_t rawStateAt_[TOUCH_COUNT] = {0, 0, 0};
  uint32_t since_[TOUCH_COUNT] = {0, 0, 0};
  uint32_t lastUpdate_ = 0;
};

}  // namespace troll
