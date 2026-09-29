// Troll Bot — three TCRT5000 reflective sensors pointing at the desk (FL, FR, REAR).
// Analog A0 pin: reflection pulls the reading down, void pushes it up.
#include "cliff.h"

namespace troll {

const uint8_t CliffSensors::pins[CLIFF_COUNT] = {PIN_CLIFF_FL, PIN_CLIFF_FR, PIN_CLIFF_REAR};

namespace {
constexpr uint8_t  CAL_SAMPLES     = 20;
constexpr uint32_t CAL_GAP_MS      = 3;
constexpr uint16_t ADC_MAX         = 4095;
constexpr uint16_t THRESHOLD_CLAMP = 4094;   // must stay reachable
const char* const  NAMES[CLIFF_COUNT] = {"FL", "FR", "REAR"};
}  // namespace

void CliffSensors::begin(const uint16_t thresholds[CLIFF_COUNT]) {
  analogReadResolution(12);
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    raw_[i] = analogRead(pins[i]);                  // attaches the pin to ADC1
    analogSetPinAttenuation(pins[i], ADC_11db);     // full 0..3.1 V range
    cliff_[i] = rawState_[i] = false;
    rawStateAt_[i] = 0;
  }
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    if (thresholds != nullptr && thresholds[i] != 0) {
      thr_[i]  = thresholds[i] > THRESHOLD_CLAMP ? THRESHOLD_CLAMP : thresholds[i];
      base_[i] = raw_[i];
      log_i("cliff %s: configured threshold %u (raw now %u)", NAMES[i], thr_[i], raw_[i]);
    } else {
      calibrateSensor(i);
    }
  }
}

void CliffSensors::calibrateSensor(uint8_t i) {
  if (i >= CLIFF_COUNT) return;
  uint32_t sum = 0;
  for (uint8_t k = 0; k < CAL_SAMPLES; k++) {
    sum += analogRead(pins[i]);
    delay(CAL_GAP_MS);
  }
  const uint16_t base = (uint16_t)(sum / CAL_SAMPLES);
  uint32_t thr = base + (uint32_t)base * CLIFF_MARGIN_PCT / 100;
  const uint32_t thrMin = (uint32_t)base + CLIFF_MIN_DELTA;
  if (thr < thrMin) thr = thrMin;
  if (thr > THRESHOLD_CLAMP) thr = THRESHOLD_CLAMP;
  base_[i] = base;
  thr_[i]  = (uint16_t)thr;
  raw_[i]  = base;
  cliff_[i] = rawState_[i] = false;
  rawStateAt_[i] = 0;
  if (base + CLIFF_MIN_DELTA > ADC_MAX) {
    log_w("cliff %s: baseline %u is too close to full scale — is the sensor over the desk? threshold %u", NAMES[i],
          base, thr_[i]);
  } else {
    log_i("cliff %s: baseline %u, threshold %u", NAMES[i], base, thr_[i]);
  }
}

void CliffSensors::calibrateOnTable() {
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) calibrateSensor(i);
}

void CliffSensors::setThreshold(uint8_t i, uint16_t v) {
  if (i >= CLIFF_COUNT) return;
  thr_[i] = v > THRESHOLD_CLAMP ? THRESHOLD_CLAMP : v;
}

void CliffSensors::update(uint32_t now) {
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    const uint16_t raw = analogRead(pins[i]);
    raw_[i] = raw;
    const bool edge = thr_[i] != 0 && raw > thr_[i];
    if (edge != rawState_[i]) {
      rawState_[i]   = edge;
      rawStateAt_[i] = now;
    }
    if (cliff_[i] != rawState_[i] && now - rawStateAt_[i] >= CLIFF_DEBOUNCE_MS) cliff_[i] = rawState_[i];
  }
}

}  // namespace troll
