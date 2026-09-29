#pragma once
// Troll Bot — two N20 motors on a DRV8833 (IN/IN, slow-decay PWM on LEDC).
#include <Arduino.h>
#include "config.h"

namespace troll {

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

}  // namespace troll
