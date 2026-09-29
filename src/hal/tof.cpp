// Troll Bot — VL53L0X time-of-flight sensor looking forward (Pololu library, continuous mode).
#include "tof.h"
#include <Wire.h>
#include <VL53L0X.h>

namespace troll {

namespace {
constexpr uint16_t IO_TIMEOUT_MS      = 50;
constexpr uint32_t CONTINUOUS_PERIOD_MS = 50;
constexpr uint32_t POLL_PERIOD_MS     = 10;      // interrupt-status poll rate (one I2C byte)
constexpr uint32_t STALL_MS           = 500;     // no reading for this long → report nothing
constexpr uint32_t RESTART_EVERY_MS   = 2000;    // ...and kick the sensor this often
constexpr uint16_t MAX_VALID_MM       = 2000;
constexpr uint8_t  ADDRESS_DEFAULT    = 0x29;

// The one device object; dev_ points at it so the header stays free of the library include.
VL53L0X g_tof;

uint16_t median3(uint16_t a, uint16_t b, uint16_t c) {
  if (a > b) { uint16_t t = a; a = b; b = t; }
  if (b > c) { uint16_t t = b; b = c; c = t; }
  if (a > b) { uint16_t t = a; a = b; b = t; }
  return b;
}
}  // namespace

bool Tof::begin() {
  ok_ = false;
  fresh_ = false;
  mm_ = filt_ = TOF_NONE_MM;
  for (uint8_t i = 0; i < 3; i++) hist_[i] = TOF_NONE_MM;
  histIdx_ = 0;
  lastPoll_ = lastReadingAt_ = lastRestartAt_ = 0;

  VL53L0X& d = g_tof;
  dev_ = &d;
  d.setBus(&Wire);
  d.setTimeout(IO_TIMEOUT_MS);          // before init(): its SPAD loops use it
  if (!d.init(true)) {
    log_w("ToF: VL53L0X not found at 0x%02X", ADDRESS_DEFAULT);
    dev_ = nullptr;
    return false;
  }
  if ((uint8_t)I2C_ADDR_VL53L0X != ADDRESS_DEFAULT) d.setAddress((uint8_t)I2C_ADDR_VL53L0X);
  d.setMeasurementTimingBudget(33000);  // default accuracy; fits inside the 50 ms period
  d.startContinuous(CONTINUOUS_PERIOD_MS);
  ok_ = true;
  lastReadingAt_ = millis();
  log_i("ToF: VL53L0X ready at 0x%02X, continuous %u ms", d.getAddress(), (unsigned)CONTINUOUS_PERIOD_MS);
  return true;
}

void Tof::update() {
  fresh_ = false;
  if (!ok_ || dev_ == nullptr) return;
  const uint32_t now = millis();
  if (now - lastPoll_ < POLL_PERIOD_MS) return;
  lastPoll_ = now;

  VL53L0X& d = *static_cast<VL53L0X*>(dev_);
  // Non-blocking: only read a range once the sensor says one is ready.
  if ((d.readReg(VL53L0X::RESULT_INTERRUPT_STATUS) & 0x07) == 0) {
    if (now - lastReadingAt_ >= STALL_MS) {
      if (mm_ != TOF_NONE_MM) {
        mm_ = filt_ = TOF_NONE_MM;
        for (uint8_t i = 0; i < 3; i++) hist_[i] = TOF_NONE_MM;
      }
      if (now - lastRestartAt_ >= RESTART_EVERY_MS) {
        lastRestartAt_ = now;
        log_w("ToF: no readings for %u ms, restarting continuous mode", (unsigned)(now - lastReadingAt_));
        d.stopContinuous();
        d.startContinuous(CONTINUOUS_PERIOD_MS);
      }
    }
    return;
  }

  uint16_t r = d.readRangeContinuousMillimeters();   // returns at once: data is ready
  lastReadingAt_ = now;
  if (d.timeoutOccurred() || r == 65535 || r > MAX_VALID_MM) r = TOF_NONE_MM;
  filt_ = r;
  hist_[histIdx_] = r;
  histIdx_ = (uint8_t)((histIdx_ + 1) % 3);
  mm_ = median3(hist_[0], hist_[1], hist_[2]);
  fresh_ = true;
}

}  // namespace troll
