#pragma once
// Troll Bot — three TCRT5000 reflective sensors pointing at the desk (FL, FR, REAR).
// Analog A0 pin: reflection pulls the reading down, void pushes it up.
//
// Fail safe: a sensor without a trustworthy threshold (calibration not done yet, or done over
// something that does not look like a desk) reports "cliff", so the wheels stay blocked on that
// side until a calibration succeeds.
#include <Arduino.h>
#include "config.h"

namespace troll {

#if HAS_CLIFF
class CliffSensors {
 public:
  // thresholds[i] != 0 → fixed by the user. thresholds[i] == 0 → automatic: sample the desk under
  // the robot and add a margin. calibrateNow = false postpones that sampling (the robot is not
  // on the desk yet); the automatic sensors report "cliff" until calibrateAuto() succeeds.
  void begin(const uint16_t thresholds[CLIFF_COUNT], bool calibrateNow = true);
  void update(uint32_t now);                  // 100 Hz, debounced
  bool     cliff(uint8_t i) const { return i < CLIFF_COUNT && cliff_[i]; }
  bool     anyFront() const { return cliff_[0] || cliff_[1]; }
  bool     all() const { return cliff_[0] && cliff_[1] && cliff_[2]; }
  uint16_t raw(uint8_t i) const { return i < CLIFF_COUNT ? raw_[i] : 0; }
  // Effective threshold, 0 = none (sensor not calibrated, reports "cliff").
  uint16_t threshold(uint8_t i) const { return i < CLIFF_COUNT ? thr_[i] : 0; }
  uint16_t baseline(uint8_t i) const { return i < CLIFF_COUNT ? base_[i] : 0; }
  bool     calibrated(uint8_t i) const { return i < CLIFF_COUNT && calibrated_[i]; }
  bool     allCalibrated() const { return calibrated_[0] && calibrated_[1] && calibrated_[2]; }
  bool     automatic(uint8_t i) const { return i < CLIFF_COUNT && auto_[i]; }
  bool     anyAutomatic() const { return auto_[0] || auto_[1] || auto_[2]; }
  // Blocking ~200 ms. Robot standing on the desk with all three sensors over it. Every sensor is
  // sampled; the result counts as fixed (it is what the panel stores). Returns false if any
  // sensor was rejected (baseline too dark / too far to leave room for an edge).
  bool     calibrateOnTable();
  // Same, but only the automatic sensors, and they stay automatic. Returns allCalibrated().
  bool     calibrateAuto();
  // v != 0 → fixed threshold. v == 0 → back to automatic, uncalibrated until calibrateAuto().
  void     setThreshold(uint8_t i, uint16_t v);

  static const uint8_t pins[CLIFF_COUNT];

 private:
  bool     calibrateSensor(uint8_t i);      // blocking ~60 ms, one sensor; false = rejected
  uint16_t raw_[CLIFF_COUNT] = {0, 0, 0};
  uint16_t base_[CLIFF_COUNT] = {0, 0, 0};
  uint16_t thr_[CLIFF_COUNT] = {0, 0, 0};
  bool     calibrated_[CLIFF_COUNT] = {false, false, false};
  bool     auto_[CLIFF_COUNT] = {true, true, true};
  bool     cliff_[CLIFF_COUNT] = {false, false, false};
  bool     rawState_[CLIFF_COUNT] = {false, false, false};
  uint32_t rawStateAt_[CLIFF_COUNT] = {0, 0, 0};
};
#else
// Lite: no edge sensors. The same interface; every sensor reads "desk" and counts as
// calibrated, so nothing downstream blocks on it. "Lifted" comes from the IMU (hal/sensors.cpp).
class CliffSensors {
 public:
  void begin(const uint16_t*, bool = true) { log_i("cliff: no edge sensors (Lite build)"); }
  void update(uint32_t) {}
  bool     cliff(uint8_t) const { return false; }
  bool     anyFront() const { return false; }
  bool     all() const { return false; }
  uint16_t raw(uint8_t) const { return 0; }
  uint16_t threshold(uint8_t) const { return 0; }
  uint16_t baseline(uint8_t) const { return 0; }
  bool     calibrated(uint8_t) const { return true; }
  bool     allCalibrated() const { return true; }
  bool     automatic(uint8_t) const { return false; }
  bool     anyAutomatic() const { return false; }
  bool     calibrateOnTable() { return true; }
  bool     calibrateAuto() { return true; }
  void     setThreshold(uint8_t, uint16_t) {}
};
#endif

}  // namespace troll
