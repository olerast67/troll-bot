// Troll Bot — three capacitive pads on the ESP32-S3 touch peripheral (raw value rises on touch).
#include "touch.h"
#include <esp_sleep.h>

namespace troll {

const uint8_t TouchPads::pins[TOUCH_COUNT] = {PIN_TOUCH_HEAD, PIN_TOUCH_BACK, PIN_TOUCH_NOSE};
uint16_t TouchPads::activePct_ = TOUCH_THRESHOLD_PCT;

namespace {
constexpr uint8_t  BASELINE_SAMPLES   = 32;
constexpr uint8_t  WAKE_SAMPLES       = 16;
constexpr uint32_t WAKE_MIN_DELTA     = 500;   // never arm a wake threshold below this
constexpr uint32_t MAX_UPDATE_GAP_MS  = 100;   // dt clamp for the baseline drift

// Median of n values (n ≤ 32), insertion sort on a scratch copy. Called only from blocking paths.
uint32_t medianOf(const uint32_t* v, uint8_t n) {
  uint32_t s[32];
  if (n > 32) n = 32;
  for (uint8_t i = 0; i < n; i++) {
    uint32_t x = v[i];
    int8_t j = (int8_t)i - 1;
    while (j >= 0 && s[j] > x) {
      s[j + 1] = s[j];
      j--;
    }
    s[j + 1] = x;
  }
  return n ? s[n / 2] : 0;
}

uint32_t sampleBaseline(uint8_t pin, uint8_t samples) {
  uint32_t buf[32];
  if (samples > 32) samples = 32;
  for (uint8_t k = 0; k < samples; k++) {
    buf[k] = touchRead(pin);
    delay(1);
  }
  return medianOf(buf, samples);
}
}  // namespace

void TouchPads::begin(uint16_t thresholdPct) {
  pct_ = thresholdPct > 100 ? thresholdPct : TOUCH_THRESHOLD_PCT;
  activePct_ = pct_;
  // The first read of a pin initialises its touch channel (benchmark + filter), so touch every
  // pad once before sampling baselines.
  for (uint8_t i = 0; i < TOUCH_COUNT; i++) touchRead(pins[i]);
  delay(20);
  recalibrate();
}

void TouchPads::recalibrate() {
  for (uint8_t i = 0; i < TOUCH_COUNT; i++) {
    const uint32_t base = sampleBaseline(pins[i], BASELINE_SAMPLES);
    base_[i]       = (float)base;
    raw_[i]        = base;
    pressed_[i]    = false;
    rawState_[i]   = false;
    rawStateAt_[i] = 0;
    since_[i]      = 0;
    if (base == 0) log_w("touch: pad %u (GPIO %u) reads 0 — not wired?", i, pins[i]);
  }
  lastUpdate_ = 0;
  log_i("touch: baseline head %u back %u nose %u, threshold %u%%", (unsigned)base_[0], (unsigned)base_[1],
        (unsigned)base_[2], pct_);
}

void TouchPads::setThresholdPct(uint16_t pct) {
  if (pct <= 100) return;
  pct_ = pct;
  activePct_ = pct;
}

void TouchPads::update(uint32_t now) {
  uint32_t dt = lastUpdate_ ? now - lastUpdate_ : 1000 / TASK_SENSORS_HZ;
  if (dt > MAX_UPDATE_GAP_MS) dt = MAX_UPDATE_GAP_MS;
  lastUpdate_ = now;
  const float drift = (float)dt / (float)TOUCH_BASELINE_TAU_MS;

  for (uint8_t i = 0; i < TOUCH_COUNT; i++) {
    const uint32_t raw = touchRead(pins[i]);
    raw_[i] = raw;
    if (raw == 0) {                       // pad missing or driver failure: never "touched"
      rawState_[i] = false;
      if (pressed_[i]) { pressed_[i] = false; since_[i] = 0; }
      continue;
    }
    if (base_[i] < 1.0f) base_[i] = (float)raw;

    const bool touched = (float)raw > base_[i] * (float)pct_ / 100.0f;
    if (touched != rawState_[i]) {
      rawState_[i]   = touched;
      rawStateAt_[i] = now;
    }
    if (pressed_[i] != rawState_[i] && now - rawStateAt_[i] >= TOUCH_DEBOUNCE_MS) {
      pressed_[i] = rawState_[i];
      since_[i]   = pressed_[i] ? rawStateAt_[i] : 0;
    }
    // Baseline follows slow drift (temperature, humidity) only while nobody touches the pad.
    if (!rawState_[i] && !pressed_[i]) base_[i] += ((float)raw - base_[i]) * drift;
  }
}

void TouchPads::enableWakeOnHead() {
  // Fresh baseline: the pad may have drifted since boot and the robot is parked now.
  uint32_t base = sampleBaseline(PIN_TOUCH_HEAD, WAKE_SAMPLES);
  if (base == 0) base = (uint32_t)base_[0];
  // On the S3 the wake threshold is an increment above the hardware benchmark, not an absolute
  // value: "touched" means raw > baseline * pct / 100, so the increment is baseline * (pct - 100) / 100.
  uint32_t delta = base * (uint32_t)(pct_ > 100 ? pct_ - 100 : 30) / 100;
  if (delta < WAKE_MIN_DELTA) delta = WAKE_MIN_DELTA;
  touchSleepWakeUpEnable(PIN_TOUCH_HEAD, delta);
  esp_sleep_enable_touchpad_wakeup();
  log_i("touch: head pad armed for deep-sleep wake (baseline %u, +%u)", (unsigned)base, (unsigned)delta);
}

}  // namespace troll
