#pragma once
// Troll Bot — MPU6050 over I2C, raw registers (no library). ±8 g, ±500 dps, DLPF 44 Hz.
// Swap the .cpp for a BMI160 / LSM6DS3 and keep this interface.
#include <Arduino.h>
#include "config.h"

namespace troll {

struct ImuSample {
  float ax = 0, ay = 0, az = 1;   // g, robot frame: x forward, y left, z up
  float gx = 0, gy = 0, gz = 0;   // deg/s, bias removed
  float tempC = 0;
};

class Imu {
 public:
  // Wire must already be started. Returns false if the chip does not answer.
  bool begin();
  bool ok() const { return ok_; }
  // One 14-byte burst read. Returns false on bus error (sample left unchanged).
  bool read(ImuSample& s);
  // Blocking ~samples*2 ms. Robot must stand still. Returns false and leaves the bias as it was
  // when the robot was moving during the measurement (rates not steady) or too few reads worked.
  bool calibrateGyro(uint16_t samples = IMU_GYRO_CAL_SAMPLES);
  // Bias tracking while the robot is known to be still. The caller decides "still" WITHOUT
  // relying on the bias (steady raw rates, quiet accelerometer, motors off). Pass the rates as
  // delivered by read() (bias already removed): whatever is left while still is bias and gets
  // folded in, slowly when it is small, quickly when the stored bias is plainly wrong.
  void trackBias(float gxRaw, float gyRaw, float gzRaw, float dtS);
  // Current bias estimate, deg/s. read() delivers raw - bias, so raw = delivered + bias.
  void bias(float& bx, float& by, float& bz) const { bx = gbx_; by = gby_; bz = gbz_; }
  // Axis mapping for how the board sits in the robot. Defaults: identity.
  void setAxisMap(int8_t mapX, int8_t mapY, int8_t mapZ);   // ±1..±3 → which raw axis, sign

 private:
  bool  writeReg(uint8_t reg, uint8_t val);
  bool  readRegs(uint8_t reg, uint8_t* buf, uint8_t len);
  // One burst read, scaled and axis-mapped, bias NOT removed. tempC may be null.
  bool  readMapped(float a[3], float g[3], float* tempC);
  bool  ok_ = false;
  float gbx_ = 0, gby_ = 0, gbz_ = 0;
  int8_t map_[3] = {1, 2, 3};
};

}  // namespace troll
