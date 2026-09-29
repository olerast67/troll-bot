// Troll Bot — deep sleep with wake on the head touch pad or a timer. Implements IPower.
#include "power.h"
#include <esp_sleep.h>
#include <driver/gpio.h>
#include "touch.h"

namespace troll {

namespace {
constexpr uint32_t DEFAULT_WAKE_MS = DEEP_SLEEP_WAKE_MS;  // 0 from the brain = the default
constexpr uint8_t  WAKE_SAMPLES    = 16;
constexpr uint32_t WAKE_MIN_DELTA  = 500;

const char* causeName(esp_sleep_wakeup_cause_t c) {
  switch (c) {
    case ESP_SLEEP_WAKEUP_TOUCHPAD: return "touchpad";
    case ESP_SLEEP_WAKEUP_TIMER:    return "timer";
    case ESP_SLEEP_WAKEUP_EXT0:     return "ext0";
    case ESP_SLEEP_WAKEUP_EXT1:     return "ext1";
    case ESP_SLEEP_WAKEUP_ULP:      return "ulp";
    case ESP_SLEEP_WAKEUP_GPIO:     return "gpio";
    case ESP_SLEEP_WAKEUP_UART:     return "uart";
    case ESP_SLEEP_WAKEUP_UNDEFINED: return "reset / power-on";
    default:                        return "other";
  }
}

// Fresh head-pad baseline: median of a few reads. main.cpp has parked the sensor task
// (SensorHub::stopTask), so nobody else reads the pads, and the robot is not being touched
// (that is the whole point of going to sleep).
uint32_t headBaseline() {
  uint32_t v[WAKE_SAMPLES];
  for (uint8_t i = 0; i < WAKE_SAMPLES; i++) {
    v[i] = touchRead(PIN_TOUCH_HEAD);
    delay(1);
  }
  for (uint8_t i = 1; i < WAKE_SAMPLES; i++) {   // insertion sort, 16 values
    const uint32_t x = v[i];
    int8_t j = (int8_t)i - 1;
    while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; }
    v[j + 1] = x;
  }
  return v[WAKE_SAMPLES / 2];
}
}  // namespace

void Power::begin() {
  // Modules were unpowered during deep sleep: release the hold and switch the rails on before
  // anybody talks to a sensor.
  gpio_deep_sleep_hold_dis();
  gpio_hold_dis((gpio_num_t)PIN_PERIPH_EN);
  pinMode(PIN_PERIPH_EN, OUTPUT);
  digitalWrite(PIN_PERIPH_EN, HIGH);
  delay(PERIPH_POWER_UP_MS);

  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  wokeByTouch_ = cause == ESP_SLEEP_WAKEUP_TOUCHPAD;
  wokeByTimer_ = cause == ESP_SLEEP_WAKEUP_TIMER;
  pending_     = false;
  wakeAfterMs_ = 0;
  if (wokeByTouch_) {
    log_i("power: woke by touch (pad %d) — somebody petted a sleeping robot", esp_sleep_get_touchpad_wakeup_status());
  } else if (wokeByTimer_) {
    log_i("power: woke by timer");
  } else {
    log_i("power: wake cause: %s (%d)", causeName(cause), (int)cause);
  }
}

void Power::requestDeepSleep(uint32_t wakeAfterMs) {
  wakeAfterMs_ = wakeAfterMs;
  pending_     = true;
  log_i("power: deep sleep requested, wake after %u ms", (unsigned)(wakeAfterMs ? wakeAfterMs : DEFAULT_WAKE_MS));
}

void Power::enterDeepSleep() {
  const uint32_t ms = wakeAfterMs_ ? wakeAfterMs_ : DEFAULT_WAKE_MS;

  // Head pad wake. On the S3 the wake threshold is an increment above the hardware benchmark
  // (the benchmark is re-taken when sleep begins), so arm it with baseline * (pct - 100) / 100 —
  // the same "raw > baseline * pct / 100" rule TouchPads uses while awake, with the same
  // percentage: the one from the settings, not the compile-time default.
  const uint32_t pct   = TouchPads::wakeThresholdPct();
  const uint32_t base  = headBaseline();
  uint32_t       delta = (uint32_t)((uint64_t)base * (pct > 100 ? pct - 100 : 30) / 100);
  if (delta < WAKE_MIN_DELTA) delta = WAKE_MIN_DELTA;
  touchSleepWakeUpEnable(PIN_TOUCH_HEAD, delta);
  esp_sleep_enable_touchpad_wakeup();
  esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000ULL);

  log_i("power: entering deep sleep — wake on head touch (baseline %u, +%u = %u%%) or in %u s", (unsigned)base,
        (unsigned)delta, (unsigned)pct, (unsigned)(ms / 1000));
  Serial.flush();
  delay(20);
  // Cut the power of every module and keep the line low for the whole sleep.
  digitalWrite(PIN_PERIPH_EN, LOW);
  gpio_hold_en((gpio_num_t)PIN_PERIPH_EN);
  gpio_deep_sleep_hold_en();
  esp_deep_sleep_start();
  // not reached
  for (;;) delay(1000);
}

}  // namespace troll
