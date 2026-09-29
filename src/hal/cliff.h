#pragma once
// Troll Bot — three TCRT5000 reflective sensors pointing at the desk (FL, FR, REAR).
// Analog A0 pin: reflection pulls the reading down, void pushes it up.
#include <Arduino.h>
#include "config.h"

namespace troll {

class CliffSensors {
 public:
  // thresholds[i] == 0 → auto-calibrate: sample the desk under the robot and add a margin.
  void begin(const uint16_t thresholds[CLIFF_COUNT]);
  void update(uint32_t now);                  // 100 Hz, debounced
  bool     cliff(uint8_t i) const { return i < CLIFF_COUNT && cliff_[i]; }
  bool     anyFront() const { return cliff_[0] || cliff_[1]; }
  bool     all() const { return cliff_[0] && cliff_[1] && cliff_[2]; }
  uint16_t raw(uint8_t i) const { return i < CLIFF_COUNT ? raw_[i] : 0; }
  uint16_t threshold(uint8_t i) const { return i < CLIFF_COUNT ? thr_[i] : 0; }
  uint16_t baseline(uint8_t i) const { return i < CLIFF_COUNT ? base_[i] : 0; }
  // Blocking ~200 ms. Robot standing on the desk with all three sensors over it.
  void     calibrateOnTable();
  void     setThreshold(uint8_t i, uint16_t v);

  static const uint8_t pins[CLIFF_COUNT];

 private:
  void     calibrateSensor(uint8_t i);      // blocking ~60 ms, one sensor
  uint16_t raw_[CLIFF_COUNT] = {0, 0, 0};
  uint16_t base_[CLIFF_COUNT] = {0, 0, 0};
  uint16_t thr_[CLIFF_COUNT] = {0, 0, 0};
  bool     cliff_[CLIFF_COUNT] = {false, false, false};
  bool     rawState_[CLIFF_COUNT] = {false, false, false};
  uint32_t rawStateAt_[CLIFF_COUNT] = {0, 0, 0};
};

}  // namespace troll
