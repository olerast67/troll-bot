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
  void     setThresholdPct(uint16_t pct) { pct_ = pct; }
  // Configure the head pad as a deep-sleep wake source.
  void     enableWakeOnHead();

  static const uint8_t pins[TOUCH_COUNT];    // HEAD, BACK, NOSE

 private:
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
