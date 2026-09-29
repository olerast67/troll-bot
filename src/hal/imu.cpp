// Troll Bot — MPU6050 over I2C, raw registers. ±8 g, ±500 dps, DLPF 44 Hz.
#include "imu.h"
#include <Wire.h>

namespace troll {

namespace {
constexpr uint8_t REG_SMPLRT_DIV   = 0x19;
constexpr uint8_t REG_CONFIG       = 0x1A;
constexpr uint8_t REG_GYRO_CONFIG  = 0x1B;
constexpr uint8_t REG_ACCEL_CONFIG = 0x1C;
constexpr uint8_t REG_ACCEL_XOUT_H = 0x3B;
constexpr uint8_t REG_PWR_MGMT_1   = 0x6B;
constexpr uint8_t REG_WHO_AM_I     = 0x75;

constexpr uint8_t WHO_AM_I_MPU6050 = 0x68;

constexpr uint8_t PWR_RESET        = 0x80;   // DEVICE_RESET
constexpr uint8_t PWR_CLK_PLL_X    = 0x01;   // wake, clock = PLL with X gyro reference
constexpr uint8_t SMPLRT_200HZ     = 0x04;   // 1 kHz / (1 + 4) with the DLPF on
constexpr uint8_t DLPF_44HZ        = 0x03;   // accel 44 Hz, gyro 42 Hz
constexpr uint8_t GYRO_FS_500DPS   = 0x08;   // FS_SEL = 1
constexpr uint8_t ACCEL_FS_8G      = 0x10;   // AFS_SEL = 2

constexpr float ACCEL_LSB_PER_G   = 4096.0f;   // ±8 g
constexpr float GYRO_LSB_PER_DPS  = 65.5f;     // ±500 dps
constexpr float BIAS_TRACK_TAU_S  = 20.0f;     // slow: the robot is "still" for minutes at a time
constexpr float BIAS_RESEED_TAU_S = 1.0f;      // fast: the stored bias is plainly wrong
constexpr float BIAS_RESEED_DPS   = 1.0f;      // residual at rest above this = wrong bias
constexpr float BIAS_LIMIT_DPS    = 20.0f;     // MPU6050 zero-rate offset is within +-20 dps
constexpr float CAL_MAX_SPREAD_DPS = 3.0f;     // max - min over the calibration, per axis

inline float clampBias(float b) {
  return b > BIAS_LIMIT_DPS ? BIAS_LIMIT_DPS : (b < -BIAS_LIMIT_DPS ? -BIAS_LIMIT_DPS : b);
}
}  // namespace

bool Imu::writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission((uint8_t)I2C_ADDR_MPU6050);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission(true) == 0;
}

bool Imu::readRegs(uint8_t reg, uint8_t* buf, uint8_t len) {
  Wire.beginTransmission((uint8_t)I2C_ADDR_MPU6050);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  const size_t got = Wire.requestFrom((uint8_t)I2C_ADDR_MPU6050, (size_t)len, true);
  if (got != len) {
    while (Wire.available()) Wire.read();
    return false;
  }
  for (uint8_t i = 0; i < len; i++) buf[i] = (uint8_t)Wire.read();
  return true;
}

bool Imu::begin() {
  ok_ = false;
  uint8_t who = 0;
  if (!readRegs(REG_WHO_AM_I, &who, 1)) {
    log_w("IMU: no answer at 0x%02X", I2C_ADDR_MPU6050);
    return false;
  }
  if (who != WHO_AM_I_MPU6050) {
    log_w("IMU: WHO_AM_I 0x%02X (expected 0x%02X) — clone or a different Invensense part, carrying on", who,
          WHO_AM_I_MPU6050);
  }
  if (!writeReg(REG_PWR_MGMT_1, PWR_RESET)) {
    log_w("IMU: reset write failed");
    return false;
  }
  delay(100);
  bool ok = writeReg(REG_PWR_MGMT_1, PWR_CLK_PLL_X);
  delay(10);
  ok &= writeReg(REG_SMPLRT_DIV, SMPLRT_200HZ);
  ok &= writeReg(REG_CONFIG, DLPF_44HZ);
  ok &= writeReg(REG_GYRO_CONFIG, GYRO_FS_500DPS);
  ok &= writeReg(REG_ACCEL_CONFIG, ACCEL_FS_8G);
  if (!ok) {
    log_w("IMU: configuration write failed");
    return false;
  }
  delay(50);   // let the DLPF settle before anyone reads
  ok_ = true;
  log_i("IMU: MPU6050 ready (±8 g, ±500 dps, DLPF 44 Hz, axis map %d %d %d)", map_[0], map_[1], map_[2]);
  return true;
}

bool Imu::readMapped(float a[3], float g[3], float* tempC) {
  uint8_t b[14];
  if (!readRegs(REG_ACCEL_XOUT_H, b, sizeof(b))) return false;
  int16_t raw[7];
  for (uint8_t i = 0; i < 7; i++) raw[i] = (int16_t)(((uint16_t)b[2 * i] << 8) | b[2 * i + 1]);

  const float ar[3] = {raw[0] / ACCEL_LSB_PER_G, raw[1] / ACCEL_LSB_PER_G, raw[2] / ACCEL_LSB_PER_G};
  const float gr[3] = {raw[4] / GYRO_LSB_PER_DPS, raw[5] / GYRO_LSB_PER_DPS, raw[6] / GYRO_LSB_PER_DPS};
  for (uint8_t k = 0; k < 3; k++) {
    const int8_t m    = map_[k];
    const uint8_t src = (uint8_t)((m < 0 ? -m : m) - 1);
    const float sign  = m < 0 ? -1.0f : 1.0f;
    a[k] = sign * ar[src];
    g[k] = sign * gr[src];
  }
  if (tempC) *tempC = raw[3] / 340.0f + 36.53f;
  return true;
}

bool Imu::read(ImuSample& s) {
  if (!ok_) return false;
  float a[3], g[3], t;
  if (!readMapped(a, g, &t)) return false;
  s.ax = a[0];
  s.ay = a[1];
  s.az = a[2];
  s.gx = g[0] - gbx_;
  s.gy = g[1] - gby_;
  s.gz = g[2] - gbz_;
  s.tempC = t;
  return true;
}

bool Imu::calibrateGyro(uint16_t samples) {
  if (!ok_ || samples == 0) return false;
  float sum[3] = {0, 0, 0};
  float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
  uint16_t n = 0;
  for (uint16_t i = 0; i < samples; i++) {
    float a[3], g[3];
    if (readMapped(a, g, nullptr)) {
      for (uint8_t k = 0; k < 3; k++) {
        sum[k] += g[k];
        if (n == 0 || g[k] < lo[k]) lo[k] = g[k];
        if (n == 0 || g[k] > hi[k]) hi[k] = g[k];
      }
      n++;
    }
    delay(2);
  }
  if (n == 0 || n < samples / 2) {
    log_w("IMU: gyro calibration got only %u/%u samples, bias left as is", n, samples);
    return false;
  }
  const float mean[3] = {sum[0] / n, sum[1] / n, sum[2] / n};
  for (uint8_t k = 0; k < 3; k++) {
    if (hi[k] - lo[k] > CAL_MAX_SPREAD_DPS || fabsf(mean[k]) > BIAS_LIMIT_DPS) {
      log_w("IMU: gyro calibration rejected, the robot was moving (axis %u: mean %.2f, spread %.2f dps) — "
            "bias left as is, it is tracked once the robot rests",
            k, mean[k], hi[k] - lo[k]);
      return false;
    }
  }
  gbx_ = mean[0];
  gby_ = mean[1];
  gbz_ = mean[2];
  log_i("IMU: gyro bias %.2f %.2f %.2f dps (%u samples)", gbx_, gby_, gbz_, n);
  return true;
}

void Imu::trackBias(float gxRaw, float gyRaw, float gzRaw, float dtS) {
  if (!ok_ || dtS <= 0) return;
  // The caller established stillness without using the bias (see imu.h), so a large residual
  // means a wrong bias (calibrated while the robot was being carried, or never calibrated), not
  // motion: re-seed quickly. A small residual is ordinary drift: follow slowly.
  const bool wrong = fabsf(gxRaw) > BIAS_RESEED_DPS || fabsf(gyRaw) > BIAS_RESEED_DPS || fabsf(gzRaw) > BIAS_RESEED_DPS;
  float k = dtS / (wrong ? BIAS_RESEED_TAU_S : BIAS_TRACK_TAU_S);
  if (k > 1.0f) k = 1.0f;
  // Inputs are bias-removed residuals: new_bias = bias + k * (raw - bias) = bias + k * residual.
  gbx_ = clampBias(gbx_ + gxRaw * k);
  gby_ = clampBias(gby_ + gyRaw * k);
  gbz_ = clampBias(gbz_ + gzRaw * k);
}

void Imu::setAxisMap(int8_t mapX, int8_t mapY, int8_t mapZ) {
  const int8_t m[3] = {mapX, mapY, mapZ};
  for (uint8_t k = 0; k < 3; k++) {
    const int8_t a = m[k] < 0 ? (int8_t)-m[k] : m[k];
    if (a < 1 || a > 3) {
      log_w("IMU: bad axis map entry %d, keeping identity", m[k]);
      return;
    }
  }
  map_[0] = mapX;
  map_[1] = mapY;
  map_[2] = mapZ;
}

}  // namespace troll
