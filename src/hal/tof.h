#pragma once
// Troll Bot — VL53L0X time-of-flight sensor looking forward (Pololu library, continuous mode).
#include <Arduino.h>
#include "config.h"

namespace troll {

class Tof {
 public:
  bool begin();                        // Wire already started; false if the sensor is missing
  void update();                       // non-blocking: picks up a new reading when ready
  bool ok() const { return ok_; }
  uint16_t mm() const { return mm_; }  // TOF_NONE_MM when nothing in range or sensor missing
  bool fresh() const { return fresh_; }

 private:
  bool     ok_ = false, fresh_ = false;
  uint16_t mm_ = TOF_NONE_MM;          // published: median of the last three readings
  uint16_t filt_ = TOF_NONE_MM;        // last raw reading (before the median)
  void*    dev_ = nullptr;             // VL53L0X* (kept opaque so this header has no library include)
  uint16_t hist_[3] = {TOF_NONE_MM, TOF_NONE_MM, TOF_NONE_MM};
  uint8_t  histIdx_ = 0;
  uint32_t lastPoll_ = 0;              // ms, last interrupt-status poll
  uint32_t lastReadingAt_ = 0;         // ms, last reading that actually arrived
  uint32_t lastRestartAt_ = 0;         // ms, last continuous-mode restart after a stall
};

}  // namespace troll
