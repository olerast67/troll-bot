#pragma once
// Troll Bot — two N20 motors on a DRV8833 (IN/IN, slow-decay PWM on LEDC).
#include <Arduino.h>
#include "config.h"

namespace troll {

#if HAS_WHEELS
class Motors {
 public:
  void begin();
  // -1..1 per side. Values below MOTOR_MIN_DUTY are bumped up so the motor actually turns.
  void drive(float left, float right);
  void stop();                                   // coast
  void brake();                                  // both inputs high
  bool moving() const { return moving_; }
  float left() const { return l_; }
  float right() const { return r_; }

 private:
  void writeSide(uint8_t in1, uint8_t in2, float v, bool invert);
  float l_ = 0, r_ = 0;
  bool  moving_ = false;
};
#else
// Lite: no chassis. The same interface with nothing behind it, so the motion controller and
// main.cpp are written once. begin() logs the fact; everything else is a no-op and the wheels
// never report "moving".
class Motors {
 public:
  void begin() { log_i("motors: none (Lite build)"); }
  void drive(float, float) {}
  void stop() {}
  void brake() {}
  bool moving() const { return false; }
  float left() const { return 0; }
  float right() const { return 0; }
};
#endif

}  // namespace troll
