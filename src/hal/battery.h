#pragma once
// Troll Bot — 1S LiPo through a 100k/100k divider on ADC1 (calibrated millivolt read).
//
// No battery on the divider (USB-only bring-up, battery switch off, divider not soldered) reads
// far below anything a protected cell can deliver. That is "no battery measured", never "empty":
// present() is false and low / critical / charging stay false.
//
// Charger detection: a TP4056 never lifts a 1S cell above 4.20 V, so a level alone cannot see it.
// The charger is recognised by the voltage step / rise it causes while the robot is not loading
// the cell, and by the level near the end of the charge.
#include <Arduino.h>
#include "config.h"

namespace troll {

class Battery {
 public:
  void begin();
  // Call at 100 Hz, samples internally at ~2 Hz. loadBusy: the wheels are running right now
  // (the sag and the recovery after it must not be mistaken for a charger).
  void update(uint32_t now, bool loadBusy = false);
  float   volts() const { return v_; }          // as measured, even without a battery
  uint8_t percent() const { return pct_; }
  bool    present() const { return present_; }  // a cell is actually connected to the divider
  bool    charging() const { return charging_; }
  bool    low() const { return low_; }
  bool    critical() const { return critical_; }

 private:
  static constexpr uint8_t TREND_SLOTS = 12;    // x 10 s = the 2 min the rise is looked for in

  void resetTrend();
  void trackCharger(uint32_t now, bool quiet);

  float    v_ = 4.0f;
  uint8_t  pct_ = 100;
  bool     present_ = true;
  bool     charging_ = false, low_ = false, critical_ = false;
  uint32_t lastSample_ = 0;
  uint8_t  lowCount_ = 0, critCount_ = 0;

  // charger detection
  bool     levelChg_ = false, trendChg_ = false;
  uint32_t loadAt_ = 0;                          // last time the wheels ran, 0 = never
  float    slot_[TREND_SLOTS] = {0};             // highest voltage of each finished 10 s slot
  uint8_t  slotN_ = 0, slotHead_ = 0;
  float    slotMax_ = 0;                         // highest voltage of the running slot
  uint32_t slotAt_ = 0;                          // start of the running slot, 0 = none
  float    peak_ = 0;                            // highest voltage since the trend fired
  float    progressRef_ = 0;                     // a charging cell keeps climbing past this
  uint32_t progressAt_ = 0;
  uint8_t  dropCount_ = 0;
};

}  // namespace troll
