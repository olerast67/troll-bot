#pragma once
// Troll Bot — deep sleep with wake on the head touch pad or a timer. Implements IPower.
#include <Arduino.h>
#include "config.h"
#include "core/robot_api.h"

namespace troll {

class Power : public IPower {
 public:
  void begin();                                   // logs the wake reason
  void requestDeepSleep(uint32_t wakeAfterMs) override;
  bool pending() const { return pending_; }
  uint32_t wakeAfterMs() const { return wakeAfterMs_; }
  // Never returns. Caller has already parked the body (screen off, servos relaxed, audio stopped).
  void enterDeepSleep();
  bool wokeByTouch() const { return wokeByTouch_; }
  bool wokeByTimer() const { return wokeByTimer_; }

 private:
  bool     pending_ = false, wokeByTouch_ = false, wokeByTimer_ = false;
  uint32_t wakeAfterMs_ = 0;
};

}  // namespace troll
