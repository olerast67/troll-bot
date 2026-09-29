// Troll Bot — PCA9685 16-channel PWM driver used for six hobby servos, raw over Wire.
//
// Register map (only what we need):
//   0x00 MODE1      bit7 RESTART, bit5 AI (auto-increment), bit4 SLEEP, bit0 ALLCALL
//   0x01 MODE2      bit2 OUTDRV (totem pole)
//   0x06 LED0_ON_L  4 registers per channel: ON_L ON_H OFF_L OFF_H
//   0xFA ALL_LED_ON_L
//   0xFE PRE_SCALE  only writable while SLEEP = 1
// Full-off bit (bit 4 of OFF_H) switches the output off entirely: the servo goes limp.
#include "servos.h"
#include <Wire.h>

namespace troll {

namespace {

constexpr uint8_t kRegMode1 = 0x00;
constexpr uint8_t kRegMode2 = 0x01;
constexpr uint8_t kRegLed0OnL = 0x06;
constexpr uint8_t kRegAllLedOnL = 0xFA;
constexpr uint8_t kRegPrescale = 0xFE;

constexpr uint8_t kMode1Restart = 0x80;
constexpr uint8_t kMode1AutoInc = 0x20;
constexpr uint8_t kMode1Sleep = 0x10;
constexpr uint8_t kMode1AllCall = 0x01;
constexpr uint8_t kMode2OutDrv = 0x04;

constexpr uint16_t kFullOff = 0x1000;           // bit 4 of OFF_H
constexpr uint32_t kOscHz = 25000000UL;         // internal oscillator
constexpr uint32_t kTicks = 4096UL;

// prescale = round(25 MHz / (4096 * 50 Hz)) - 1 = 121 → ~50.4 Hz, close enough for servos.
constexpr uint8_t kPrescale =
    (uint8_t)(((kOscHz + (kTicks * SERVO_PWM_HZ) / 2) / (kTicks * SERVO_PWM_HZ)) - 1);

// Period in microseconds at the nominal frequency (20000 at 50 Hz).
constexpr uint32_t kPeriodUs = 1000000UL / SERVO_PWM_HZ;

}  // namespace

bool Servos::begin() {
  ok_ = false;
  for (uint8_t i = 0; i < SERVO_COUNT; ++i) {
    attached_[i] = false;
    deg_[i] = 90;
  }

  Wire.beginTransmission(I2C_ADDR_PCA9685);
  if (Wire.endTransmission() != 0) {
    log_w("servos: PCA9685 not found at 0x%02X — servos disabled", I2C_ADDR_PCA9685);
    return false;
  }

  // Bring the chip into a known state: sleep, program the prescaler, wake, restart.
  bool good = writeReg(kRegMode1, kMode1AllCall);                       // reset-ish
  good &= writeReg(kRegMode1, kMode1Sleep | kMode1AllCall);              // SLEEP = 1
  good &= writeReg(kRegPrescale, kPrescale);                             // needs SLEEP
  good &= writeReg(kRegMode1, kMode1AutoInc | kMode1AllCall);            // wake, AI on
  delay(5);                                                              // oscillator ≥ 500 us
  good &= writeReg(kRegMode1, kMode1Restart | kMode1AutoInc | kMode1AllCall);
  good &= writeReg(kRegMode2, kMode2OutDrv);                             // push-pull outputs
  if (!good) {
    log_e("servos: PCA9685 answered but configuration failed");
    return false;
  }
  ok_ = true;
  // Every output off until the motion task asks for a pose: no twitch at boot.
  detachAll();
  log_i("servos: PCA9685 ready, prescale %u (%lu Hz), pulse %u..%u us", (unsigned)kPrescale,
        (unsigned long)SERVO_PWM_HZ, (unsigned)SERVO_MIN_US, (unsigned)SERVO_MAX_US);
  return true;
}

void Servos::writeDeg(uint8_t ch, float deg) {
  if (ch >= SERVO_COUNT) return;
  if (deg < 0) deg = 0;
  if (deg > 180) deg = 180;
  deg_[ch] = deg;
  const float us = (float)SERVO_MIN_US + (deg / 180.0f) * (float)(SERVO_MAX_US - SERVO_MIN_US);
  writeUs(ch, (uint16_t)(us + 0.5f));
}

void Servos::writeUs(uint8_t ch, uint16_t us) {
  if (ch >= SERVO_COUNT) return;
  if (us < SERVO_MIN_US) us = SERVO_MIN_US;
  if (us > SERVO_MAX_US) us = SERVO_MAX_US;
  attached_[ch] = true;
  if (!ok_) return;                     // chip missing: bookkeeping only
  // 12-bit ticks over one period: 20000 us → 4096 ticks.
  uint32_t ticks = ((uint32_t)us * kTicks + kPeriodUs / 2) / kPeriodUs;
  if (ticks > 4095) ticks = 4095;
  setPwm(ch, 0, (uint16_t)ticks);
}

void Servos::detach(uint8_t ch) {
  if (ch >= SERVO_COUNT) return;
  attached_[ch] = false;
  if (!ok_) return;
  setPwm(ch, 0, kFullOff);
}

void Servos::detachAll() {
  for (uint8_t i = 0; i < SERVO_COUNT; ++i) attached_[i] = false;
  if (!ok_) return;
  // ALL_LED registers: one transaction switches every output off.
  Wire.beginTransmission(I2C_ADDR_PCA9685);
  Wire.write(kRegAllLedOnL);
  Wire.write((uint8_t)0);
  Wire.write((uint8_t)0);
  Wire.write((uint8_t)(kFullOff & 0xFF));
  Wire.write((uint8_t)(kFullOff >> 8));
  if (Wire.endTransmission() != 0) log_w("servos: detachAll I2C error");
}

bool Servos::writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(I2C_ADDR_PCA9685);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool Servos::setPwm(uint8_t ch, uint16_t on, uint16_t off) {
  Wire.beginTransmission(I2C_ADDR_PCA9685);
  Wire.write((uint8_t)(kRegLed0OnL + 4 * ch));   // auto-increment covers the next 3 registers
  Wire.write((uint8_t)(on & 0xFF));
  Wire.write((uint8_t)(on >> 8));
  Wire.write((uint8_t)(off & 0xFF));
  Wire.write((uint8_t)(off >> 8));
  return Wire.endTransmission() == 0;
}

}  // namespace troll
