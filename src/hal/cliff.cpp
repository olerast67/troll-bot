// Troll Bot — three TCRT5000 reflective sensors pointing at the desk (FL, FR, REAR).
// Analog A0 pin: reflection pulls the reading down, void pushes it up.
#include "cliff.h"

#if HAS_CLIFF   // the Lite build has the inert CliffSensors from cliff.h

namespace troll {

const uint8_t CliffSensors::pins[CLIFF_COUNT] = {PIN_CLIFF_FL, PIN_CLIFF_FR, PIN_CLIFF_REAR};

namespace {
constexpr uint8_t  CAL_SAMPLES     = 20;
constexpr uint32_t CAL_GAP_MS      = 3;
constexpr uint16_t THRESHOLD_CLAMP = 4094;   // a fixed threshold must stay reachable
// A baseline above this is not a desk under the sensor (robot in the hand, sensor over the
// edge, surface too dark): baseline + margin would run into full scale and the sensor would go
// blind. 3000 + 35 % = 4050, the last value that still fits.
constexpr uint16_t BASELINE_MAX    = 3000;
const char* const  NAMES[CLIFF_COUNT] = {"FL", "FR", "REAR"};
}  // namespace

void CliffSensors::begin(const uint16_t thresholds[CLIFF_COUNT], bool calibrateNow) {
  analogReadResolution(12);
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    raw_[i] = analogRead(pins[i]);                  // attaches the pin to ADC1
    analogSetPinAttenuation(pins[i], ADC_11db);     // full 0..3.1 V range
    cliff_[i] = rawState_[i] = false;
    rawStateAt_[i] = 0;
  }
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    if (thresholds != nullptr && thresholds[i] != 0) {
      thr_[i]        = thresholds[i] > THRESHOLD_CLAMP ? THRESHOLD_CLAMP : thresholds[i];
      base_[i]       = raw_[i];
      auto_[i]       = false;
      calibrated_[i] = true;
      log_i("cliff %s: configured threshold %u (raw now %u)", NAMES[i], thr_[i], raw_[i]);
    } else {
      auto_[i] = true;
      if (calibrateNow) {
        calibrateSensor(i);
      } else {
        thr_[i]        = 0;
        base_[i]       = raw_[i];
        calibrated_[i] = false;
        cliff_[i] = rawState_[i] = true;            // fail safe until the calibration is done
      }
    }
  }
}

bool CliffSensors::calibrateSensor(uint8_t i) {
  if (i >= CLIFF_COUNT) return false;
  uint32_t sum = 0;
  for (uint8_t k = 0; k < CAL_SAMPLES; k++) {
    sum += analogRead(pins[i]);
    delay(CAL_GAP_MS);
  }
  const uint16_t base = (uint16_t)(sum / CAL_SAMPLES);
  uint32_t thr = base + (uint32_t)base * CLIFF_MARGIN_PCT / 100;
  const uint32_t thrMin = (uint32_t)base + CLIFF_MIN_DELTA;
  if (thr < thrMin) thr = thrMin;
  base_[i] = base;
  raw_[i]  = base;
  rawStateAt_[i] = 0;

  if (base > BASELINE_MAX || thr > THRESHOLD_CLAMP) {
    // Never accept a threshold that had to be clamped: report "cliff" instead.
    thr_[i]        = 0;
    calibrated_[i] = false;
    cliff_[i] = rawState_[i] = true;
    log_w("cliff %s: baseline %u is not a desk (limit %u) — calibration rejected, sensor reports an edge",
          NAMES[i], base, (unsigned)BASELINE_MAX);
    return false;
  }
  thr_[i]        = (uint16_t)thr;
  calibrated_[i] = true;
  cliff_[i] = rawState_[i] = false;
  log_i("cliff %s: baseline %u, threshold %u", NAMES[i], base, thr_[i]);
  return true;
}

bool CliffSensors::calibrateOnTable() {
  bool ok = true;
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    const bool good = calibrateSensor(i);
    auto_[i] = !good;            // accepted = fixed from now on; rejected = retried automatically
    ok &= good;
  }
  return ok;
}

bool CliffSensors::calibrateAuto() {
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    if (auto_[i]) calibrateSensor(i);
  }
  return allCalibrated();
}

void CliffSensors::setThreshold(uint8_t i, uint16_t v) {
  if (i >= CLIFF_COUNT) return;
  if (v == 0) {
    auto_[i]       = true;
    calibrated_[i] = false;
    thr_[i]        = 0;
    return;
  }
  thr_[i]        = v > THRESHOLD_CLAMP ? THRESHOLD_CLAMP : v;
  auto_[i]       = false;
  calibrated_[i] = true;
}

void CliffSensors::update(uint32_t now) {
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    const uint16_t raw = analogRead(pins[i]);
    raw_[i] = raw;
    const bool edge = !calibrated_[i] || raw > thr_[i];
    if (edge != rawState_[i]) {
      rawState_[i]   = edge;
      rawStateAt_[i] = now;
    }
    if (cliff_[i] != rawState_[i] && now - rawStateAt_[i] >= CLIFF_DEBOUNCE_MS) cliff_[i] = rawState_[i];
  }
}

}  // namespace troll

#endif  // HAS_CLIFF
