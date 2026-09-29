// Troll Bot — 1S LiPo through a 100k/100k divider on ADC1 (calibrated millivolt read).
#include "battery.h"

namespace troll {

namespace {
constexpr uint32_t SAMPLE_PERIOD_MS = 500;     // 2 Hz
constexpr float    EMA_K            = 0.2f;
constexpr uint8_t  CONFIRM_SAMPLES  = 5;       // low / critical need this many in a row
constexpr float    RELEASE_HYST_V   = 0.10f;   // flags clear this far above their threshold
constexpr float    CHARGE_HYST_V    = 0.05f;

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
  v_         = sum / 4.0f;
  pct_       = percentOf(v_);
  charging_  = v_ > VBAT_CHARGING;
  low_       = false;
  critical_  = false;
  lowCount_  = critCount_ = 0;
  lastSample_ = 0;
  log_i("battery: %.2f V (%u%%)%s", v_, pct_, charging_ ? ", charger connected" : "");
}

void Battery::update(uint32_t now) {
  if (lastSample_ != 0 && now - lastSample_ < SAMPLE_PERIOD_MS) return;
  lastSample_ = now ? now : 1;

  const float v = readVolts();
  v_ += (v - v_) * EMA_K;
  pct_ = percentOf(v_);

  // Charger: above VBAT_CHARGING, released a little lower so a noisy edge does not flicker.
  if (!charging_ && v_ > VBAT_CHARGING) charging_ = true;
  else if (charging_ && v_ < VBAT_CHARGING - CHARGE_HYST_V) charging_ = false;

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
