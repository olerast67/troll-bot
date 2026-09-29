#pragma once
// Troll Bot — 1S LiPo through a 100k/100k divider on ADC1 (calibrated millivolt read).
#include <Arduino.h>
#include "config.h"

namespace troll {

class Battery {
 public:
  void begin();
  void update(uint32_t now);           // call at 100 Hz, samples internally at ~2 Hz
  float   volts() const { return v_; }
  uint8_t percent() const { return pct_; }
  bool    charging() const { return charging_; }
  bool    low() const { return low_; }
  bool    critical() const { return critical_; }

 private:
  float    v_ = 4.0f;
  uint8_t  pct_ = 100;
  bool     charging_ = false, low_ = false, critical_ = false;
  uint32_t lastSample_ = 0;
  uint8_t  lowCount_ = 0, critCount_ = 0;
};

}  // namespace troll
