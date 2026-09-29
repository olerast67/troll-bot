// Troll Bot — 1S LiPo through a 100k/100k divider on ADC1 (calibrated millivolt read).
#include "battery.h"

namespace troll {

namespace {
constexpr uint32_t SAMPLE_PERIOD_MS = 500;     // 2 Hz
constexpr float    EMA_K            = 0.2f;
constexpr float    EMA_SNAP_V       = 0.5f;    // a jump this big is a switch flipped, not noise
constexpr uint8_t  CONFIRM_SAMPLES  = 5;       // low / critical need this many in a row
constexpr float    RELEASE_HYST_V   = 0.10f;   // flags clear this far above their threshold
constexpr float    CHARGE_HYST_V    = 0.05f;

// A protected 1S cell is cut off at about 2.4-2.5 V and the boost converter gives up long before
// that, so a running ESP that measures less is not looking at a battery at all.
constexpr float    PRESENT_MIN_V    = VBAT_ABSENT;

// Charger by level: the end of a TP4056 charge sits at 4.20 V, a resting cell settles below it.
// VBAT_CHARGING from config.h is honoured when somebody sets it lower.
constexpr float    CHARGE_LEVEL_V   = VBAT_CHARGING < 4.18f ? VBAT_CHARGING : 4.18f;

// Charger by trend. 1 A into the cell lifts the terminal voltage by roughly 0.1 V at once and it
// keeps climbing afterwards; pulling the plug drops it by the same step.
constexpr uint32_t TREND_SLOT_MS      = 10000;
constexpr float    TREND_RISE_V       = 0.04f;    // above the lowest of the last 2 min = charger
constexpr float    TREND_FALL_V       = 0.04f;    // below the peak = charger gone
constexpr uint8_t  TREND_FALL_SAMPLES = 20;       // ...for 10 s
constexpr float    TREND_PROGRESS_V   = 0.01f;    // a charging cell gains at least this...
constexpr uint32_t TREND_STALL_MS     = 600000;   // ...every 10 min, else it was not a charger
constexpr uint32_t LOAD_SETTLE_MS     = 30000;    // the cell recovers this long after the wheels stop

struct CurvePoint { float v; float pct; };
// Resting LiPo curve, coarse but honest.
constexpr CurvePoint CURVE[] = {{3.3f, 0}, {3.5f, 10}, {3.7f, 40}, {3.9f, 70}, {4.1f, 95}, {4.2f, 100}};
constexpr uint8_t CURVE_N = sizeof(CURVE) / sizeof(CURVE[0]);

uint8_t percentOf(float v) {
  if (v <= CURVE[0].v) return 0;
  if (v >= CURVE[CURVE_N - 1].v) return 100;
  for (uint8_t i = 1; i < CURVE_N; i++) {
    if (v <= CURVE[i].v) {
      const float t = (v - CURVE[i - 1].v) / (CURVE[i].v - CURVE[i - 1].v);
      const float p = CURVE[i - 1].pct + t * (CURVE[i].pct - CURVE[i - 1].pct);
      return (uint8_t)(p + 0.5f);
    }
  }
  return 100;
}

float readVolts() {
  return (float)analogReadMilliVolts(PIN_VBAT) * VBAT_DIVIDER / 1000.0f;
}
}  // namespace

void Battery::begin() {
  analogReadResolution(12);
  analogRead(PIN_VBAT);                         // attach the pin
  analogSetPinAttenuation(PIN_VBAT, ADC_11db);  // 4.25 V / 2 = 2.1 V, inside the 12 dB range
  // Seed the filter with a real reading so the first snapshot is not the 4.0 V default.
  float sum = 0;
  for (uint8_t i = 0; i < 4; i++) {
    sum += readVolts();
    delay(2);
  }
  v_          = sum / 4.0f;
  pct_        = percentOf(v_);
  present_    = v_ >= PRESENT_MIN_V;
  levelChg_   = present_ && v_ > CHARGE_LEVEL_V;
  charging_   = levelChg_;
  low_        = false;
  critical_   = false;
  lowCount_   = critCount_ = 0;
  lastSample_ = 0;
  loadAt_     = 0;
  resetTrend();
  if (present_) {
    log_i("battery: %.2f V (%u%%)%s", v_, pct_, charging_ ? ", charger connected" : "");
  } else {
    log_w("battery: %.2f V on the divider, no battery measured (USB power or switch off): "
          "low / critical warnings are off", v_);
  }
}

void Battery::resetTrend() {
  trendChg_   = false;
  slotN_      = slotHead_ = 0;
  slotAt_     = 0;
  slotMax_    = 0;
  peak_       = progressRef_ = 0;
  progressAt_ = 0;
  dropCount_  = 0;
}

void Battery::trackCharger(uint32_t now, bool quiet) {
  // ---- by level, released a little lower so a noisy edge does not flicker
  if (!levelChg_ && v_ > CHARGE_LEVEL_V) levelChg_ = true;
  else if (levelChg_ && v_ < CHARGE_LEVEL_V - CHARGE_HYST_V) levelChg_ = false;

  // ---- by trend, judged only while the wheels are not pulling the cell down
  if (!quiet) {
    slotN_ = slotHead_ = 0;      // the history would hold the sag: start over afterwards
    slotAt_ = 0;
    dropCount_ = 0;
  } else {
    if (slotAt_ == 0) {
      slotAt_  = now ? now : 1;
      slotMax_ = v_;
    } else if (now - slotAt_ >= TREND_SLOT_MS) {
      // Slots keep their highest value: a short dip (a scream on the speaker, a servo stalling)
      // that is over within the slot leaves no low point to "rise" from.
      slot_[slotHead_] = slotMax_;
      slotHead_ = (uint8_t)((slotHead_ + 1) % TREND_SLOTS);
      if (slotN_ < TREND_SLOTS) slotN_++;
      slotAt_  = now ? now : 1;
      slotMax_ = v_;
    } else if (v_ > slotMax_) {
      slotMax_ = v_;
    }

    if (!trendChg_) {
      if (slotN_ > 0) {
        float lowest = slot_[0];
        for (uint8_t i = 1; i < slotN_; i++) {
          if (slot_[i] < lowest) lowest = slot_[i];
        }
        if (v_ - lowest >= TREND_RISE_V) {
          trendChg_   = true;
          peak_       = progressRef_ = v_;
          progressAt_ = now;
          dropCount_  = 0;
          log_i("battery: charger connected (%.2f V, up from %.2f V)", v_, lowest);
        }
      }
    } else {
      if (v_ > peak_) peak_ = v_;
      if (v_ >= progressRef_ + TREND_PROGRESS_V) {
        progressRef_ = v_;
        progressAt_  = now;
      }
      if (v_ < peak_ - TREND_FALL_V) {
        if (dropCount_ < 255) dropCount_++;
      } else {
        dropCount_ = 0;
      }
      const bool fell    = dropCount_ >= TREND_FALL_SAMPLES;
      const bool stalled = !levelChg_ && now - progressAt_ >= TREND_STALL_MS;
      if (fell || stalled) {
        log_i("battery: charger gone (%.2f V, %s)", v_, fell ? "voltage fell" : "voltage stopped rising");
        resetTrend();
      }
    }
  }

  charging_ = levelChg_ || trendChg_;
}

void Battery::update(uint32_t now, bool loadBusy) {
  if (loadBusy) loadAt_ = now ? now : 1;
  if (lastSample_ != 0 && now - lastSample_ < SAMPLE_PERIOD_MS) return;
  lastSample_ = now ? now : 1;

  const float v = readVolts();
  if (fabsf(v - v_) > EMA_SNAP_V) v_ = v;       // battery switched on / off: follow at once
  else v_ += (v - v_) * EMA_K;
  pct_ = percentOf(v_);

  // Nothing on the divider: not a battery, so neither empty nor charging.
  const bool present = v_ >= PRESENT_MIN_V;
  if (present != present_) {
    present_  = present;
    levelChg_ = false;
    resetTrend();
    if (present) {
      log_i("battery: connected, %.2f V (%u%%)", v_, pct_);
    } else {
      log_w("battery: %.2f V on the divider, no battery measured: low / critical warnings are off", v_);
    }
  }
  if (!present_) {
    charging_ = low_ = critical_ = false;
    lowCount_ = critCount_ = 0;
    return;
  }

  const bool quiet = !loadBusy && (loadAt_ == 0 || now - loadAt_ >= LOAD_SETTLE_MS);
  trackCharger(now, quiet);

  // Low / critical: N consecutive samples below, cleared with hysteresis (or by the charger).
  if (v_ < VBAT_LOW) {
    if (lowCount_ < 255) lowCount_++;
  } else {
    lowCount_ = 0;
  }
  if (!low_ && lowCount_ >= CONFIRM_SAMPLES) low_ = true;
  else if (low_ && (v_ > VBAT_LOW + RELEASE_HYST_V || charging_)) { low_ = false; lowCount_ = 0; }

  if (v_ < VBAT_CRITICAL) {
    if (critCount_ < 255) critCount_++;
  } else {
    critCount_ = 0;
  }
  if (!critical_ && critCount_ >= CONFIRM_SAMPLES) critical_ = true;
  else if (critical_ && (v_ > VBAT_CRITICAL + RELEASE_HYST_V || charging_)) { critical_ = false; critCount_ = 0; }
}

}  // namespace troll
