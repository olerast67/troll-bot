// Troll Bot — two N20 motors on a DRV8833 in IN/IN mode, driven with slow-decay PWM.
//
// Slow decay ("brake" between PWM pulses) gives the N20 much better torque at low speed
// than fast decay (coast). With IN/IN control that means:
//   forward : IN1 = high (full duty), IN2 = PWM(max - duty)
//   reverse : IN2 = high (full duty), IN1 = PWM(max - duty)
//   coast   : both low
//   brake   : both high
// so the "off" part of every period shorts the motor through the high-side switches.
#include "motors.h"

#if HAS_WHEELS   // the Lite build has the inert Motors from motors.h

namespace troll {

namespace {

constexpr uint32_t kMaxDuty = (1u << MOTOR_PWM_BITS) - 1u;   // 255 at 8 bits; ledcWrite treats
                                                            // it as "full on" in core 3.x
constexpr float kDeadband = 0.02f;                          // |v| below this = stop

inline float clamp1(float v) { return v < -1.f ? -1.f : (v > 1.f ? 1.f : v); }

// Map |v| in (0, 1] onto [MOTOR_MIN_DUTY, MOTOR_MAX_DUTY] so the motor really turns.
inline uint32_t dutyFor(float mag) {
  const float span = (float)(MOTOR_MAX_DUTY - MOTOR_MIN_DUTY);
  float d = (float)MOTOR_MIN_DUTY + mag * span + 0.5f;
  if (d > (float)MOTOR_MAX_DUTY) d = (float)MOTOR_MAX_DUTY;
  if (d > (float)kMaxDuty) d = (float)kMaxDuty;
  return (uint32_t)d;
}

}  // namespace

void Motors::begin() {
  const uint8_t pins[4] = {PIN_MOT_AIN1, PIN_MOT_AIN2, PIN_MOT_BIN1, PIN_MOT_BIN2};
  for (uint8_t i = 0; i < 4; ++i) {
    if (!ledcAttach(pins[i], MOTOR_PWM_HZ, MOTOR_PWM_BITS)) {
      log_e("motors: ledcAttach failed on pin %u", pins[i]);
    }
    ledcWrite(pins[i], 0);
  }
  l_ = r_ = 0;
  moving_ = false;
  log_i("motors: DRV8833 on %u/%u %u/%u, %u Hz %u-bit, duty %u..%u", PIN_MOT_AIN1, PIN_MOT_AIN2,
        PIN_MOT_BIN1, PIN_MOT_BIN2, (unsigned)MOTOR_PWM_HZ, (unsigned)MOTOR_PWM_BITS,
        (unsigned)MOTOR_MIN_DUTY, (unsigned)MOTOR_MAX_DUTY);
}

void Motors::drive(float left, float right) {
  left = clamp1(left);
  right = clamp1(right);
  if (fabsf(left) < kDeadband) left = 0;
  if (fabsf(right) < kDeadband) right = 0;
  writeSide(PIN_MOT_AIN1, PIN_MOT_AIN2, left, MOTOR_LEFT_INVERT != 0);
  writeSide(PIN_MOT_BIN1, PIN_MOT_BIN2, right, MOTOR_RIGHT_INVERT != 0);
  l_ = left;
  r_ = right;
  moving_ = (left != 0.f) || (right != 0.f);
}

void Motors::stop() {
  // Coast: both inputs low, the wheels roll freely.
  ledcWrite(PIN_MOT_AIN1, 0);
  ledcWrite(PIN_MOT_AIN2, 0);
  ledcWrite(PIN_MOT_BIN1, 0);
  ledcWrite(PIN_MOT_BIN2, 0);
  l_ = r_ = 0;
  moving_ = false;
}

void Motors::brake() {
  // Both inputs high: the motor is shorted through the high side, active braking.
  ledcWrite(PIN_MOT_AIN1, kMaxDuty);
  ledcWrite(PIN_MOT_AIN2, kMaxDuty);
  ledcWrite(PIN_MOT_BIN1, kMaxDuty);
  ledcWrite(PIN_MOT_BIN2, kMaxDuty);
  l_ = r_ = 0;
  moving_ = false;
}

void Motors::writeSide(uint8_t in1, uint8_t in2, float v, bool invert) {
  if (invert) v = -v;
  if (v == 0.f) {                       // already deadbanded by drive()
    ledcWrite(in1, 0);
    ledcWrite(in2, 0);
    return;
  }
  const uint32_t duty = dutyFor(fabsf(v));
  const uint32_t pwm = kMaxDuty - duty;   // slow decay: the "off" phase is a brake, not a coast
  if (v > 0.f) {
    ledcWrite(in1, kMaxDuty);
    ledcWrite(in2, pwm);
  } else {
    ledcWrite(in2, kMaxDuty);
    ledcWrite(in1, pwm);
  }
}

}  // namespace troll

#endif  // HAS_WHEELS
