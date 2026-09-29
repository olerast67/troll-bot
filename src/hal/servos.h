#pragma once
// Troll Bot — six servos on a PCA9685 (raw I2C, 50 Hz).
#include <Arduino.h>
#include "config.h"

namespace troll {

class Servos {
 public:
  bool begin();                                   // Wire already started; false if chip missing
  bool ok() const { return ok_; }
  void writeDeg(uint8_t ch, float deg);           // 0..180, clamped
  void writeUs(uint8_t ch, uint16_t us);
  void detach(uint8_t ch);                        // PWM off → servo goes limp, no buzz
  void detachAll();
  bool attached(uint8_t ch) const { return ch < SERVO_COUNT && attached_[ch]; }
  float lastDeg(uint8_t ch) const { return ch < SERVO_COUNT ? deg_[ch] : 0; }

 private:
  bool writeReg(uint8_t reg, uint8_t val);
  bool setPwm(uint8_t ch, uint16_t on, uint16_t off);
  bool  ok_ = false;
  bool  attached_[SERVO_COUNT] = {false, false, false, false, false, false};
  float deg_[SERVO_COUNT] = {90, 90, 90, 90, 90, 90};
};

}  // namespace troll
