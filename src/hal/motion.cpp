// Troll Bot — MotionController: the 50 Hz body task (core 1, prio 3).
//
// Threading: every IMotion method (brain task) and rawServo (async_tcp task) only writes a
// request under mux_ and returns. The task copies the requests once per tick inside the same
// critical section (tiny copies, no I/O) and then works on its own private state. The two
// brain-visible results, gesture_ and mState_, are written by the brain immediately on request
// (so gestureBusy()/maneuverState() are right in the very next brain tick) and by the task only
// under mux_ and only when no newer request is pending.
//
// Sign conventions (see ARCHITECTURE.md §2): heading grows clockwise seen from above, so a
// positive Turn is a right turn, and a positive head position is the robot looking right.
// Owner at ownerHeading_ → relative bearing wrapDeg(ownerHeading_ - heading) > 0 = on the right.
#include "motion.h"
#include "diag.h"
#include <esp_random.h>
#include <math.h>

namespace troll {

namespace {

constexpr float    kNeutralEars       = 0.7f;    // relaxed, slightly perky
constexpr float    kWriteThresholdDeg = 0.3f;    // servo write only when the angle moved this much
constexpr float    kBreathDeg         = 2.0f;    // idle head "breathing" amplitude
constexpr uint32_t kBreathPeriodMs    = 4000;
constexpr float    kBreathRampPerTick = 0.08f;   // fades the breathing in/out over ~0.5 s
constexpr uint32_t kDriveHoldMs       = 2000;    // a direct drive() expires unless refreshed

constexpr float    kStraightDuty      = 0.6f;
constexpr float    kCreepDuty         = 0.35f;
constexpr float    kDodgeDuty         = 0.9f;
constexpr float    kWanderDuty        = 0.4f;
constexpr float    kPivotDuty         = 0.4f;    // in-place pivots inside the edge maneuvers
constexpr float    kTurnDuty          = 0.5f;
constexpr float    kTurnMinDuty       = 0.3f;    // floor while slowing down in the last 20°
constexpr float    kTurnTolDeg        = 4.f;
constexpr float    kTurnSlowZoneDeg   = 20.f;
constexpr uint32_t kTurnTimeoutMs     = 4000;
constexpr uint32_t kGoToEdgeTimeoutMs = 12000;
constexpr uint32_t kAlignTimeoutMs    = 12000;
constexpr uint32_t kAlignVerifyMs     = 1200;    // creep window while verifying the alignment
constexpr uint8_t  kAlignMaxFixes     = 3;
constexpr uint32_t kFollowTimeoutMs   = 25000;
constexpr uint32_t kEdgePeekTimeoutMs = 12000;
constexpr uint16_t kTofBlockedMm      = 60;      // something is right against the nose
constexpr uint32_t kWiggleDefaultMs   = 400;
constexpr uint32_t kWiggleFlipMs      = 30;
constexpr float    kWiggleDuty        = 0.8f;
constexpr float    kWanderDefaultS    = 20.f;
constexpr float    kDefaultMoveCm     = 5.f;
constexpr uint32_t kEdgeMemoryMs      = 30000;   // AlignEdgeRight trusts a GoToEdge this recent

// Limits for the maneuver parameter (it can come straight from the web panel).
constexpr float    kMaxTurnDeg        = 720.f;
constexpr float    kMaxMoveCm         = 100.f;
constexpr float    kMaxWanderS        = 120.f;
constexpr float    kMaxWiggleMs       = 5000.f;

// The wheels only turn on cliff data younger than this. The sensor task publishes every 10 ms;
// it goes quiet during a panel calibration or on a stuck I2C bus.
#ifdef CLIFF_SNAPSHOT_MAX_AGE_MS
constexpr uint32_t kSnapshotMaxAgeMs  = CLIFF_SNAPSHOT_MAX_AGE_MS;
#else
constexpr uint32_t kSnapshotMaxAgeMs  = 60;
#endif

inline float easeInOutCubic(float t) {
  if (t <= 0.f) return 0.f;
  if (t >= 1.f) return 1.f;
  if (t < 0.5f) return 4.f * t * t * t;
  const float u = -2.f * t + 2.f;
  return 1.f - u * u * u * 0.5f;
}

// Fraction of full PWM the motor really gets for a logical |v| (after the MIN_DUTY bump).
// Used to turn "cm" and "deg" into a duration for the time-based moves.
inline float speedFraction(float v) {
  const float m = fabsf(v);
  if (m < 0.02f) return 0.f;
  return ((float)MOTOR_MIN_DUTY + m * (float)(MOTOR_MAX_DUTY - MOTOR_MIN_DUTY)) /
         (float)MOTOR_MAX_DUTY;
}

inline bool isCliffSignalManeuver(Maneuver m) {
  // These treat the edge as information, not as an accident: the guard still blocks the
  // forward component, but does not cancel them.
  return m == Maneuver::GoToEdge || m == Maneuver::EdgePeek || m == Maneuver::FollowEdge ||
         m == Maneuver::AlignEdgeRight || m == Maneuver::Wander;
}

inline float clampLogical(uint8_t ch, float v) {
  if (ch == SRV_HEAD || ch == SRV_TAIL) return clampf(v, -1.f, 1.f);
  return clampf(v, 0.f, 1.f);
}

}  // namespace

// ============================================================================ setup / task

void MotionController::begin(Motors& motors, Servos& servos, SensorHub& sensors) {
  motors_ = &motors;
  servos_ = &servos;
  sensors_ = &sensors;
  lcg_ = esp_random() | 1u;

  const uint32_t now = millis();
  for (uint8_t i = 0; i < SERVO_COUNT; ++i) {
    axes_[i] = Axis{};
    axes_[i].cur = (i == SRV_EAR_L || i == SRV_EAR_R) ? kNeutralEars : 0.f;
    axes_[i].from = axes_[i].to = axes_[i].cur;
    written_[i] = -1000.f;
    axisReq_[i] = AxisReq{};
  }
  relaxed_ = true;
  lastServoMove_ = now;
  breathAmp_ = 0;
  // Boot pose: every servo to neutral once, then the relax timer lets them go limp.
  poseNeutral(600, now);

  gesture_ = gRun_ = Gesture::None;
  m_ = mRun_ = Maneuver::None;
  mState_ = ManeuverState::Idle;
  prim_ = Prim::None;
  mCmdL_ = mCmdR_ = 0;
  lastL_ = lastR_ = 0;
  motorsOn_ = false;
  snapStale_ = false;
  brakeArmed_ = braking_ = false;
  servoNoise_ = false;
  testReq_ = testActive_ = false;
  motors_->stop();
  log_i("motion: ready (servos %s, variant %s)", servos_->ok() ? "ok" : "missing", TROLL_VARIANT_NAME);
}

void MotionController::startTask() {
  xTaskCreatePinnedToCore(taskEntry, "motion", TASK_MOTION_STACK, this, TASK_PRIO_MOTION, nullptr,
                          CORE_REALTIME);
}

void MotionController::taskEntry(void* self) {
  static_cast<MotionController*>(self)->loop();
}

void MotionController::loop() {
  const TickType_t period = pdMS_TO_TICKS(1000 / TASK_MOTION_HZ);
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    const uint32_t now = millis();
    snap_ = sensors_->snapshot();

    consumeRequests(now);
    tickGesture(now);
    tickManeuver(snap_, now);

    if (testActive_ && (int32_t)(now - testUntil_) >= 0) testActive_ = false;

    float l = 0, r = 0;
    if (testActive_) {
      l = testL_;
      r = testR_;
    } else if (mRun_ != Maneuver::None) {
      l = mCmdL_;
      r = mCmdR_;
    } else if (driveActive_) {
      l = driveL_;
      r = driveR_;
    }
    applyDrive(l, r, snap_);
    tickServos(now);

    // The microphone hears the servos. Report gestures and eased moves, not the idle head
    // "breathing" (that would mute the mic for good).
    bool servoNoise = gRun_ != Gesture::None;
    for (uint8_t i = 0; i < SERVO_COUNT && !servoNoise; ++i) servoNoise = axes_[i].active;
    if (servoNoise != servoNoise_) {
      servoNoise_ = servoNoise;
      sensors_->setSelfNoise(NoiseSource::Servos, servoNoise);
    }

    vTaskDelayUntil(&last, period);
  }
}

// ============================================================================ brain-facing

void MotionController::drive(float left, float right) {
  const uint32_t now = millis();
  if (wheelsLocked()) left = right = 0;   // still cancels a maneuver, like stop()
  portENTER_CRITICAL(&mux_);
  reqL_ = clampf(left, -1.f, 1.f);
  reqR_ = clampf(right, -1.f, 1.f);
  driveRequested_ = fabsf(reqL_) >= 0.02f || fabsf(reqR_) >= 0.02f;
  driveAt_ = now;
  // Manual driving pre-empts whatever maneuver is running.
  if (mState_ == ManeuverState::Running) mState_ = ManeuverState::Idle;
  mReqPending_ = false;
  mCancelPending_ = true;
  portEXIT_CRITICAL(&mux_);
}

void MotionController::stop() {
  portENTER_CRITICAL(&mux_);
  reqL_ = reqR_ = 0;
  driveRequested_ = false;
  if (mState_ == ManeuverState::Running) mState_ = ManeuverState::Idle;
  mReqPending_ = false;
  mCancelPending_ = true;
  portEXIT_CRITICAL(&mux_);
}

bool MotionController::startManeuver(Maneuver m, float param) {
  if (m == Maneuver::None || m >= Maneuver::_Count) return false;
  if (!motors_ || !sensors_) return false;
  if (m != Maneuver::Stop && wheelsLocked()) return false;   // wheels off in the settings / update running
  // The parameter may come unchecked from the panel: refuse NaN / infinity and bring the rest
  // into a range the task can work with (bounded wrapDeg loops, defined float → integer casts).
  if (!__builtin_isfinite(param)) return false;
  switch (m) {
    case Maneuver::Forward:
    case Maneuver::Backward:      param = clampf(param, 0.f, kMaxMoveCm); break;
    case Maneuver::Turn:          param = clampf(param, -kMaxTurnDeg, kMaxTurnDeg); break;
    case Maneuver::TurnToHeading: param = fmodf(param, 360.f); break;
    case Maneuver::Wander:        param = clampf(param, 0.f, kMaxWanderS); break;
    case Maneuver::Wiggle:        param = clampf(param, 0.f, kMaxWiggleMs); break;
    default:                      param = 0.f; break;   // the others take no parameter
  }
  portENTER_CRITICAL(&mux_);
  m_ = m;
  mParam_ = param;
  mState_ = ManeuverState::Running;
  mReqPending_ = true;
  mCancelPending_ = false;
  reqL_ = reqR_ = 0;
  driveRequested_ = false;
  portEXIT_CRITICAL(&mux_);
  return true;
}

void MotionController::cancelManeuver() {
  portENTER_CRITICAL(&mux_);
  mState_ = ManeuverState::Idle;
  m_ = Maneuver::None;
  mReqPending_ = false;
  mCancelPending_ = true;
  portEXIT_CRITICAL(&mux_);
}

void MotionController::head(float pos, uint16_t ms) {
  portENTER_CRITICAL(&mux_);
  axisReq_[SRV_HEAD] = AxisReq{pos, ms, true};
  portEXIT_CRITICAL(&mux_);
}

void MotionController::paw(float pos, uint16_t ms) {
  portENTER_CRITICAL(&mux_);
  axisReq_[SRV_PAW] = AxisReq{pos, ms, true};
  portEXIT_CRITICAL(&mux_);
}

void MotionController::jaw(float pos, uint16_t ms) {
  portENTER_CRITICAL(&mux_);
  axisReq_[SRV_JAW] = AxisReq{pos, ms, true};
  portEXIT_CRITICAL(&mux_);
}

void MotionController::ears(float left, float right, uint16_t ms) {
  portENTER_CRITICAL(&mux_);
  axisReq_[SRV_EAR_L] = AxisReq{left, ms, true};
  axisReq_[SRV_EAR_R] = AxisReq{right, ms, true};
  portEXIT_CRITICAL(&mux_);
}

void MotionController::tail(float pos, uint16_t ms) {
  portENTER_CRITICAL(&mux_);
  axisReq_[SRV_TAIL] = AxisReq{pos, ms, true};
  portEXIT_CRITICAL(&mux_);
}

void MotionController::gesture(Gesture g) {
  if (g >= Gesture::_Count) return;
  portENTER_CRITICAL(&mux_);
  gesture_ = g;                 // gestureBusy() is true right away; None cancels
  gestureReqPending_ = true;
  portEXIT_CRITICAL(&mux_);
}

void MotionController::relax() {
  portENTER_CRITICAL(&mux_);
  relaxReq_ = true;
  gesture_ = Gesture::Relax;
  gestureReqPending_ = false;   // consumeRequests starts it through relaxReq_
  reqL_ = reqR_ = 0;
  driveRequested_ = false;
  if (mState_ == ManeuverState::Running) mState_ = ManeuverState::Idle;
  mReqPending_ = false;
  mCancelPending_ = true;
  portEXIT_CRITICAL(&mux_);
}

bool MotionController::testWheels(float left, float right, uint16_t ms) {
  if (!motors_ || !sensors_ || wheelsLocked()) return false;
  if (!__builtin_isfinite(left) || !__builtin_isfinite(right)) return false;
  if (ms > 1000) ms = 1000;
  portENTER_CRITICAL(&mux_);
  testReqL_ = clampf(left, -1.f, 1.f);
  testReqR_ = clampf(right, -1.f, 1.f);
  testReqMs_ = ms;
  testReq_ = true;
  // The test owns the wheels: whatever was driving stops.
  reqL_ = reqR_ = 0;
  driveRequested_ = false;
  if (mState_ == ManeuverState::Running) mState_ = ManeuverState::Idle;
  mReqPending_ = false;
  mCancelPending_ = true;
  portEXIT_CRITICAL(&mux_);
  return true;
}

void MotionController::rawServo(uint8_t ch, float deg) {
  if (ch >= SERVO_COUNT || !SRV_PRESENT(ch)) return;   // Lite: channels 1, 2, 5 are empty
  portENTER_CRITICAL(&mux_);
  rawReqDeg_[ch] = clampf(deg, 0.f, 180.f);
  rawReqMask_ |= (uint8_t)(1u << ch);
  gesture_ = Gesture::None;     // a servo test should not fight a choreography
  gestureReqPending_ = true;
  portEXIT_CRITICAL(&mux_);
}

// ============================================================================ requests → task

void MotionController::consumeRequests(uint32_t now) {
  AxisReq ax[SERVO_COUNT];
  float   raw[SERVO_COUNT];
  uint8_t rawMask = 0;
  Gesture newG = Gesture::None;
  Maneuver newM = Maneuver::None;
  float   newP = 0;
  bool    gPend = false, mPend = false, mCancel = false, doRelax = false;
  bool    tPend = false;
  float   tL = 0, tR = 0;
  uint16_t tMs = 0;

  portENTER_CRITICAL(&mux_);
  if (testReq_) {
    testReq_ = false;
    tPend = true;
    tL = testReqL_;
    tR = testReqR_;
    tMs = testReqMs_;
  }
  for (uint8_t i = 0; i < SERVO_COUNT; ++i) {
    ax[i] = axisReq_[i];
    axisReq_[i].pending = false;
    raw[i] = rawReqDeg_[i];
  }
  rawMask = rawReqMask_;
  rawReqMask_ = 0;
  if (gestureReqPending_) {
    gestureReqPending_ = false;
    gPend = true;
    newG = gesture_;
  }
  if (mCancelPending_) {
    mCancelPending_ = false;
    mCancel = true;
  }
  if (mReqPending_) {
    mReqPending_ = false;
    mPend = true;
    newM = m_;
    newP = mParam_;
  }
  if (driveRequested_ && elapsed(now, driveAt_) > kDriveHoldMs) driveRequested_ = false;
  driveActive_ = driveRequested_;
  driveL_ = reqL_;
  driveR_ = reqR_;
  if (relaxReq_) {
    relaxReq_ = false;
    doRelax = true;
  }
  portEXIT_CRITICAL(&mux_);

  // --- apply outside the lock, in call order: cancel, start, relax, gesture, axes, raw
  if (mCancel || mPend || doRelax) testActive_ = false;   // stop / a new move ends a wheel test
  if ((mCancel || doRelax || mPend) && mRun_ != Maneuver::None) {
    diag.printf("[MAN] %s cancelled", maneuverName(mRun_));
  }
  if (mCancel) {
    mRun_ = Maneuver::None;
    prim_ = Prim::None;
    mCmdL_ = mCmdR_ = 0;
  }
  if (tPend) {
    testActive_ = tMs > 0 && (tL != 0.f || tR != 0.f);
    testL_ = tL;
    testR_ = tR;
    testUntil_ = now + tMs;
    driveActive_ = false;
  }
  if (mPend) startManeuverNow(newM, newP, snap_, now);
  if (doRelax) {
    mRun_ = Maneuver::None;
    prim_ = Prim::None;
    mCmdL_ = mCmdR_ = 0;
    driveActive_ = false;
    gRun_ = Gesture::Relax;
    gStart_ = true;
  }
  if (gPend) {
    gRun_ = newG;
    gStart_ = true;
  }
  for (uint8_t i = 0; i < SERVO_COUNT; ++i) {
    if (ax[i].pending) setAxis(axes_[i], ax[i].target, ax[i].ms, now);
  }
  for (uint8_t i = 0; i < SERVO_COUNT; ++i) {
    if (rawMask & (1u << i)) setAxis(axes_[i], degToLogical(i, raw[i]), 0, now);
  }
}

// ============================================================================ servos

float MotionController::logicalToDeg(uint8_t ch, float v) const {
  switch (ch) {
    case SRV_HEAD:  return (float)SRV_HEAD_CENTER + clampf(v, -1.f, 1.f) * (float)SRV_HEAD_RANGE;
    case SRV_PAW:   return (float)SRV_PAW_RETRACTED +
                           clampf(v, 0.f, 1.f) * (float)(SRV_PAW_EXTENDED - SRV_PAW_RETRACTED);
    case SRV_JAW:   return (float)SRV_JAW_CLOSED +
                           clampf(v, 0.f, 1.f) * (float)(SRV_JAW_OPEN - SRV_JAW_CLOSED);
    case SRV_EAR_L:
    case SRV_EAR_R: return (float)SRV_EAR_DOWN +
                           clampf(v, 0.f, 1.f) * (float)(SRV_EAR_UP - SRV_EAR_DOWN);
    case SRV_TAIL:  return (float)SRV_TAIL_CENTER + clampf(v, -1.f, 1.f) * (float)SRV_TAIL_RANGE;
    default:        return 90.f;
  }
}

float MotionController::degToLogical(uint8_t ch, float deg) const {
  auto span = [](float a, float b, float d) {
    const float s = b - a;
    return (fabsf(s) < 0.01f) ? 0.f : (d - a) / s;
  };
  switch (ch) {
    case SRV_HEAD:  return clampf(span(0.f, (float)SRV_HEAD_RANGE, deg - (float)SRV_HEAD_CENTER), -1.f, 1.f);
    case SRV_PAW:   return clampf(span((float)SRV_PAW_RETRACTED, (float)SRV_PAW_EXTENDED, deg), 0.f, 1.f);
    case SRV_JAW:   return clampf(span((float)SRV_JAW_CLOSED, (float)SRV_JAW_OPEN, deg), 0.f, 1.f);
    case SRV_EAR_L:
    case SRV_EAR_R: return clampf(span((float)SRV_EAR_DOWN, (float)SRV_EAR_UP, deg), 0.f, 1.f);
    case SRV_TAIL:  return clampf(span(0.f, (float)SRV_TAIL_RANGE, deg - (float)SRV_TAIL_CENTER), -1.f, 1.f);
    default:        return 0.f;
  }
}

void MotionController::setAxis(Axis& a, float target, uint16_t ms, uint32_t now) {
  const uint8_t ch = (uint8_t)(&a - axes_);
  a.from = a.cur;
  a.to = clampLogical(ch, target);
  a.startAt = now;
  a.ms = ms;
  a.active = true;
}

void MotionController::poseNeutral(uint16_t ms, uint32_t now) {
  setHead(0.f, ms, now);
  setPaw(0.f, ms, now);
  setJaw(0.f, ms, now);
  setEars(kNeutralEars, kNeutralEars, ms, now);
  setTail(0.f, ms, now);
}

void MotionController::tickServos(uint32_t now) {
  bool anyActive = false;
  for (uint8_t i = 0; i < SERVO_COUNT; ++i) {
    if (axes_[i].active) { anyActive = true; break; }
  }
  if (anyActive && relaxed_) {
    // Waking up from limp: rewrite every channel so the whole body holds its pose again.
    relaxed_ = false;
    for (uint8_t i = 0; i < SERVO_COUNT; ++i) written_[i] = -1000.f;
  }

  // Idle breathing: only when nothing else moves the head; faded so it never jumps.
  const bool breathe = !relaxed_ && gRun_ == Gesture::None && mRun_ == Maneuver::None &&
                       !axes_[SRV_HEAD].active;
  breathAmp_ += breathe ? kBreathRampPerTick : -kBreathRampPerTick;
  breathAmp_ = clampf(breathAmp_, 0.f, kBreathDeg);

  for (uint8_t i = 0; i < SERVO_COUNT; ++i) {
    Axis& a = axes_[i];
    if (a.active) {
      lastServoMove_ = now;
      float t = 1.f;
      if (a.ms > 0) t = (float)elapsed(now, a.startAt) / (float)a.ms;
      if (t >= 1.f) {
        a.cur = a.to;
        a.active = false;
      } else {
        a.cur = a.from + (a.to - a.from) * easeInOutCubic(t);
      }
    }
    if (relaxed_) continue;                     // limp: nothing to write
    if (!SRV_PRESENT(i)) continue;              // Lite: the paw, jaw and tail channels are empty
    float deg = logicalToDeg(i, a.cur);
    if (i == SRV_HEAD && breathAmp_ > 0.01f) {
      const float phase = (float)(now % kBreathPeriodMs) / (float)kBreathPeriodMs;
      deg += breathAmp_ * sinf(phase * 6.2831853f);
    }
    if (fabsf(deg - written_[i]) > kWriteThresholdDeg) {
      servos_->writeDeg(i, deg);
      written_[i] = deg;
    }
  }

  if (!relaxed_ && elapsed(now, lastServoMove_) > (uint32_t)SERVO_RELAX_AFTER_MS) {
    servos_->detachAll();
    relaxed_ = true;
    breathAmp_ = 0;
  }
}

// ============================================================================ gestures

float MotionController::ownerRelDeg(float heading) const {
  return wrapDeg(ownerHeading_ - heading);
}

void MotionController::tickGesture(uint32_t now) {
  if (gRun_ == Gesture::None) {
    gStart_ = false;
    return;
  }
  int32_t hold;
  if (gStart_) {
    gStart_ = false;
    gStep_ = 0;
    hold = gestureStep(now);
  } else {
    if (elapsed(now, gStepAt_) < gHold_) return;
    ++gStep_;
    hold = gestureStep(now);
  }
  if (hold < 0) {
    gRun_ = Gesture::None;
    portENTER_CRITICAL(&mux_);
    if (!gestureReqPending_) gesture_ = Gesture::None;
    portEXIT_CRITICAL(&mux_);
    return;
  }
  gStepAt_ = now;
  gHold_ = (uint32_t)hold;
}

// Applies the pose of step gStep_ for the running gesture and returns how long to hold it
// before the next step, or -1 when the gesture is over. Poses are logical units.
int32_t MotionController::gestureStep(uint32_t now) {
  const uint8_t st = gStep_;
  switch (gRun_) {
    case Gesture::None:
      return -1;

    case Gesture::LookAtOwner: {
      if (st > 0) return -1;
      const float rel = clampf(ownerRelDeg(snap_.heading), -(float)SRV_HEAD_RANGE, (float)SRV_HEAD_RANGE);
      setHead(rel / (float)SRV_HEAD_RANGE, 500, now);   // slow, with eye contact
      setEars(1.f, 1.f, 300, now);
      return 550;
    }

    case Gesture::LookAway: {
      if (st > 0) return -1;
      const float rel = ownerRelDeg(snap_.heading);
      const float away = (rel >= 0.f) ? -60.f : 60.f;   // the side the owner is not on
      setHead(away / (float)SRV_HEAD_RANGE, 600, now);
      setEars(0.15f, 0.15f, 350, now);
      return 650;
    }

    case Gesture::HeadShake:
      switch (st) {
        case 0: setHead(-0.35f, 150, now); return 160;
        case 1: setHead( 0.35f, 150, now); return 160;
        case 2: setHead(-0.25f, 140, now); return 150;
        case 3: setHead( 0.25f, 140, now); return 150;
        case 4: setHead( 0.f,   200, now); return 220;
        default: return -1;
      }

    case Gesture::Nod:
      // The head only pans, so the nod is done cat-style: both ears dip and rise twice.
      switch (st) {
        case 0: setEars(0.3f, 0.3f, 160, now); return 180;
        case 1: setEars(0.9f, 0.9f, 160, now); return 180;
        case 2: setEars(0.3f, 0.3f, 160, now); return 180;
        case 3: setEars(kNeutralEars, kNeutralEars, 200, now); return 220;
        default: return -1;
      }

    case Gesture::Squirm:
      switch (st) {
        case 0:
          gScratch_[SRV_HEAD] = axes_[SRV_HEAD].cur;
          setHead(axes_[SRV_HEAD].cur + rndBetween(-0.15f, 0.15f), 400, now);
          setEars(rndBetween(0.5f, 0.9f), rndBetween(0.5f, 0.9f), 350, now);
          setTail(rndBetween(-0.3f, 0.3f), 400, now);
          return 500;
        case 1:
          setHead(gScratch_[SRV_HEAD], 450, now);
          setEars(kNeutralEars, kNeutralEars, 400, now);
          setTail(0.f, 450, now);
          return 480;
        default: return -1;
      }

    case Gesture::PawWindup: {
      // "15° back", slowly, and hold: pull the paw 15° toward retracted. When it already rests
      // at the mechanical stop there is nowhere to pull back to, so it creeps 15° out instead —
      // the visible twitch that says "I'm about to do it". Ears flatten a little.
      if (st > 0) return -1;
      const float span = (float)(SRV_PAW_EXTENDED - SRV_PAW_RETRACTED);
      const float curDeg = logicalToDeg(SRV_PAW, axes_[SRV_PAW].cur);
      float target = curDeg - 15.f;
      if (target < (float)SRV_PAW_RETRACTED + 3.f) target = (float)SRV_PAW_RETRACTED + 15.f;
      setPaw((target - (float)SRV_PAW_RETRACTED) / span, 700, now);
      setEars(0.45f, 0.45f, 500, now);
      return 700;
    }

    case Gesture::PawSwipe:
      switch (st) {
        case 0: setPaw(1.f, 180, now); setEars(0.3f, 0.3f, 150, now); return 200;   // whack
        case 1: setPaw(0.f, 400, now); setEars(kNeutralEars, kNeutralEars, 300, now); return 420;
        default: return -1;
      }

    case Gesture::PawTap:
      switch (st) {
        case 0: setPaw(0.35f, 120, now); return 130;
        case 1: setPaw(0.05f, 120, now); return 130;
        case 2: setPaw(0.35f, 120, now); return 130;
        case 3: setPaw(0.f,   160, now); return 170;
        default: return -1;
      }

    case Gesture::PawRetract:
      if (st > 0) return -1;
      setPaw(0.f, 300, now);
      return 320;

    case Gesture::Bite:
      switch (st) {
        case 0: setJaw(1.f, 200, now); setEars(0.2f, 0.2f, 180, now); return 230;   // open
        case 1: setJaw(0.f, 80, now); return 120;                                    // snap
        case 2: setEars(kNeutralEars, kNeutralEars, 250, now); return 250;
        default: return -1;
      }

    case Gesture::Yap: {
      // Six open/close cycles, the head wobbles with the chatter.
      if (st < 12) {
        const bool open = (st % 2) == 0;
        setJaw(open ? 0.6f : 0.05f, 85, now);
        setHead(axes_[SRV_HEAD].cur + (open ? 0.06f : -0.06f), 85, now);
        return 95;
      }
      if (st == 12) { setJaw(0.f, 120, now); return 130; }
      return -1;
    }

    case Gesture::EarsBack:
      if (st > 0) return -1;
      setEars(0.1f, 0.1f, 250, now);
      return 270;

    case Gesture::EarsUp:
      if (st > 0) return -1;
      setEars(1.f, 1.f, 250, now);
      return 270;

    case Gesture::EarsPerk:
      switch (st) {
        case 0: setEars(1.f,   1.f,   120, now); return 130;
        case 1: setEars(0.75f, 0.75f, 120, now); return 130;
        case 2: setEars(1.f,   1.f,   120, now); return 130;
        case 3: setEars(0.9f,  0.9f,  150, now); return 150;
        default: return -1;
      }

    case Gesture::TailWag:
      switch (st) {
        case 0: setTail( 0.8f, 180, now); return 190;
        case 1: setTail(-0.8f, 180, now); return 190;
        case 2: setTail( 0.8f, 180, now); return 190;
        case 3: setTail(-0.8f, 180, now); return 190;
        case 4: setTail( 0.f,  250, now); return 260;
        default: return -1;
      }

    case Gesture::TailDroop:
      // Tail servo convention: -1 hangs down when it is mounted vertically.
      if (st > 0) return -1;
      setTail(-0.9f, 700, now);
      return 700;

    case Gesture::TailFlick:
      switch (st) {
        case 0: setTail(0.9f, 100, now); return 110;
        case 1: setTail(0.f,  220, now); return 230;
        default: return -1;
      }

    case Gesture::Flail: {
      // Two seconds of thrashing: 17 random poses at ~110 ms, then back to neutral.
      if (st < 17) {
        setHead(rndBetween(-1.f, 1.f), 90, now);
        setPaw(rndBetween(0.f, 1.f), 90, now);
        setJaw(rndBetween(0.f, 1.f), 90, now);
        setEars(rndBetween(0.f, 1.f), rndBetween(0.f, 1.f), 90, now);
        setTail(rndBetween(-1.f, 1.f), 90, now);
        return 110;
      }
      if (st == 17) { poseNeutral(300, now); return 320; }
      return -1;
    }

    case Gesture::Shiver: {
      // Ten quick alternating micro-moves around the current head position, then settle.
      if (st == 0) gScratch_[SRV_HEAD] = axes_[SRV_HEAD].cur;
      if (st < 10) {
        const float s = (st % 2) ? 1.f : -1.f;
        setHead(gScratch_[SRV_HEAD] + s * 0.08f, 50, now);
        setEars(kNeutralEars + s * 0.1f, kNeutralEars - s * 0.1f, 50, now);
        setTail(s * 0.15f, 50, now);
        return 60;
      }
      if (st == 10) {
        setHead(gScratch_[SRV_HEAD], 150, now);
        setEars(kNeutralEars, kNeutralEars, 150, now);
        setTail(0.f, 150, now);
        return 160;
      }
      return -1;
    }

    case Gesture::Nap:
      if (st > 0) return -1;
      setHead(0.f, 900, now);
      setPaw(0.f, 700, now);
      setJaw(0.f, 400, now);
      setEars(0.05f, 0.05f, 900, now);
      setTail(-0.6f, 900, now);
      return 950;

    case Gesture::Wake:
      switch (st) {
        case 0:   // stretch one way
          setEars(0.2f, 0.2f, 500, now);
          setHead(-0.3f, 600, now);
          setPaw(0.35f, 600, now);
          return 650;
        case 1:   // stretch the other way and yawn
          setEars(1.f, 1.f, 500, now);
          setHead(0.3f, 500, now);
          setPaw(0.5f, 500, now);
          setJaw(0.5f, 400, now);
          setTail(0.5f, 500, now);
          return 700;
        case 2:
          poseNeutral(500, now);
          return 520;
        default: return -1;
      }

    case Gesture::Bow:
      switch (st) {
        case 0:
          setHead(0.f, 400, now);
          setEars(0.3f, 0.3f, 500, now);
          setPaw(0.6f, 500, now);
          setTail(-0.5f, 500, now);
          return 800;
        case 1:
          poseNeutral(500, now);
          return 520;
        default: return -1;
      }

    case Gesture::Relax:
      switch (st) {
        case 0:
          poseNeutral(450, now);
          return 480;
        case 1:   // pose reached: go limp right now instead of waiting for the relax timer
          servos_->detachAll();
          relaxed_ = true;
          breathAmp_ = 0;
          return -1;
        default: return -1;
      }

    default:
      return -1;
  }
  return -1;
}

// ============================================================================ maneuvers

void MotionController::startManeuverNow(Maneuver m, float param, const SensorSnapshot& s,
                                        uint32_t now) {
  mRun_ = m;
  mRunParam_ = param;
  mStep_ = 0;
  mCount_ = 0;
  mStartAt_ = mStepAt_ = now;
  mHeading0_ = s.heading;
  mTargetHeading_ = s.heading;
  prim_ = Prim::None;
  mCmdL_ = mCmdR_ = 0;
  primFail_ = "unknown";
  {
    // Integers only: this runs on the motion task's stack.
    const long tenths = lroundf(param * 10.f);
    const long mag = tenths < 0 ? -tenths : tenths;
    diag.printf("[MAN] %s start param=%s%ld.%ld", maneuverName(m), tenths < 0 ? "-" : "", mag / 10,
                mag % 10);
  }

  switch (m) {
    case Maneuver::Stop:
      finishManeuver(ManeuverState::Done);
      break;

    case Maneuver::Forward:
      primStraight(param > 0.f ? param : kDefaultMoveCm, kStraightDuty, true, now);
      break;

    case Maneuver::Backward:
      primStraight(-(param > 0.f ? param : kDefaultMoveCm), kStraightDuty, true, now);
      break;

    case Maneuver::Turn:
      if (fabsf(param) < kTurnTolDeg) finishManeuver(ManeuverState::Done);
      else primTurn(param, s.heading, now);
      break;

    case Maneuver::TurnToHeading: {
      const float d = wrapDeg(param - s.heading);
      if (fabsf(d) < kTurnTolDeg) finishManeuver(ManeuverState::Done);
      else primTurn(d, s.heading, now);
      break;
    }

    case Maneuver::AlignEdgeRight: {
      // See tickManeuver for the algorithm. Which sensor found the edge tells the approach angle.
      float adj = 0.f;
      if (elapsed(now, edgeAt_) < kEdgeMemoryMs) {
        if (edgeFirst_ == 0) adj = 12.f;         // FL first: rotated clockwise, turn a bit more
        else if (edgeFirst_ == 1) adj = -12.f;   // FR first: rotated counter-clockwise, a bit less
      }
      primTurn(-(90.f + adj), s.heading, now);   // negative = left = counter-clockwise
      break;
    }

    case Maneuver::Dodge:
      primStraight(-5.f, kDodgeDuty, true, now);
      break;

    case Maneuver::GoToEdge:
    case Maneuver::FollowEdge:
    case Maneuver::EdgePeek:
    case Maneuver::Wiggle:
    case Maneuver::Wander:
      break;   // driven step by step in tickManeuver

    default:
      finishManeuver(ManeuverState::Failed, "unknown_maneuver");
      break;
  }
}

void MotionController::finishManeuver(ManeuverState st, const char* reason) {
  if (mRun_ != Maneuver::None) {
    if (st == ManeuverState::Done) {
      diag.printf("[MAN] %s done", maneuverName(mRun_));
    } else {
      diag.printf("[MAN] %s failed reason=%s", maneuverName(mRun_), reason ? reason : "unknown");
    }
  }
  mRun_ = Maneuver::None;
  prim_ = Prim::None;
  mCmdL_ = mCmdR_ = 0;
  portENTER_CRITICAL(&mux_);
  if (!mReqPending_ && !mCancelPending_) mState_ = st;
  portEXIT_CRITICAL(&mux_);
}

// ---- driving primitives -------------------------------------------------------------

void MotionController::primStraight(float cm, float duty, bool cliffGuard, uint32_t now) {
  prim_ = Prim::Straight;
  primDuty_ = (cm < 0.f) ? -duty : duty;
  const float cmPerS = MOTION_CM_PER_S * speedFraction(duty);
  primMs_ = (cmPerS > 0.01f) ? (uint32_t)(fabsf(cm) / cmPerS * 1000.f) : 0;
  primStartAt_ = now;
  primCliffGuard_ = cliffGuard;
}

void MotionController::primTurn(float deltaDeg, float heading, uint32_t now) {
  prim_ = Prim::Turn;
  primTarget_ = wrapDeg(heading + deltaDeg);
  primDuty_ = (deltaDeg < 0.f) ? -kTurnDuty : kTurnDuty;
  primStartAt_ = now;
  primGyro_ = sensors_->imuOk();
  // Without a gyro fall back to a timed spin at the configured rate.
  const float degPerS = MOTION_DEG_PER_S * speedFraction(kTurnDuty);
  primMs_ = (degPerS > 0.01f) ? (uint32_t)(fabsf(deltaDeg) / degPerS * 1000.f) : 0;
  primCliffGuard_ = false;
}

void MotionController::primHold(uint32_t ms, uint32_t now) {
  prim_ = Prim::Hold;
  primMs_ = ms;
  primStartAt_ = now;
  primDuty_ = 0;
  primCliffGuard_ = false;
}

MotionController::PrimResult MotionController::primTick(const SensorSnapshot& s, uint32_t now,
                                                        float& l, float& r) {
  const uint32_t t = elapsed(now, primStartAt_);
  switch (prim_) {
    case Prim::None:
      l = r = 0;
      return PrimResult::Done;

    case Prim::Hold:
      l = r = 0;
      if (t >= primMs_) { prim_ = Prim::None; return PrimResult::Done; }
      return PrimResult::Running;

    case Prim::Straight: {
      if (primCliffGuard_) {
        const bool front = s.cliff[0] || s.cliff[1];
        if ((primDuty_ > 0.f && front) || (primDuty_ < 0.f && s.cliff[2])) {
          l = r = 0;
          prim_ = Prim::None;
          primFail_ = "cliff";
          return PrimResult::Failed;
        }
      }
      if (t >= primMs_) {
        l = r = 0;
        prim_ = Prim::None;
        return PrimResult::Done;
      }
      l = r = primDuty_;
      return PrimResult::Running;
    }

    case Prim::Turn: {
      if (!primGyro_) {   // timed fallback
        if (t >= primMs_) { l = r = 0; prim_ = Prim::None; return PrimResult::Done; }
        l = primDuty_;
        r = -primDuty_;
        return PrimResult::Running;
      }
      const float err = wrapDeg(primTarget_ - s.heading);
      if (fabsf(err) < kTurnTolDeg) {
        l = r = 0;
        prim_ = Prim::None;
        return PrimResult::Done;
      }
      if (t > kTurnTimeoutMs) {
        l = r = 0;
        prim_ = Prim::None;
        primFail_ = "turn_timeout";
        return PrimResult::Failed;
      }
      // Slow down over the last 20° so the gyro loop does not overshoot.
      const float zone = fabsf(err) < kTurnSlowZoneDeg ? fabsf(err) / kTurnSlowZoneDeg : 1.f;
      const float duty = kTurnMinDuty + (kTurnDuty - kTurnMinDuty) * zone;
      if (err > 0.f) { l = duty;  r = -duty; }   // clockwise = right: left wheel forward
      else           { l = -duty; r = duty;  }
      return PrimResult::Running;
    }
  }
  l = r = 0;
  return PrimResult::Done;
}

// ---- the maneuvers -------------------------------------------------------------------

void MotionController::tickManeuver(const SensorSnapshot& s, uint32_t now) {
  if (mRun_ == Maneuver::None) return;
  const uint32_t t = elapsed(now, mStartAt_);
  const bool fl = s.cliff[0], fr = s.cliff[1];
  float l = 0, r = 0;

  switch (mRun_) {
    case Maneuver::Stop:
      finishManeuver(ManeuverState::Done);
      return;

    case Maneuver::Forward:
    case Maneuver::Backward:
    case Maneuver::Turn:
    case Maneuver::TurnToHeading: {
      const PrimResult pr = primTick(s, now, l, r);
      if (pr != PrimResult::Running) {
        finishManeuver(pr == PrimResult::Done ? ManeuverState::Done : ManeuverState::Failed, primFail_);
        return;
      }
      break;
    }

    case Maneuver::GoToEdge: {
      // Creep until a front sensor sees void, remember which one, back off 2 cm.
      if (t > kGoToEdgeTimeoutMs) { finishManeuver(ManeuverState::Failed, "timeout"); return; }
      if (mStep_ == 0) {
        if (s.tofMm < kTofBlockedMm) { finishManeuver(ManeuverState::Failed, "blocked"); return; }
        if (fl || fr) {
          edgeFirst_ = (fl && fr) ? 2 : (fl ? 0 : 1);
          edgeAt_ = now;
          lastCliffAt_ = now;
          mStep_ = 1;
          primStraight(-2.f, kStraightDuty, true, now);
        } else {
          l = r = kCreepDuty;
        }
      }
      if (mStep_ == 1) {
        const PrimResult pr = primTick(s, now, l, r);
        if (pr != PrimResult::Running) {
          finishManeuver(pr == PrimResult::Done ? ManeuverState::Done : ManeuverState::Failed, primFail_);
          return;
        }
      }
      break;
    }

    case Maneuver::AlignEdgeRight: {
      // Rotate so the desk edge runs along the right (paw) side.
      // Precondition: GoToEdge just finished — the robot stands ~2 cm from the edge, roughly
      // facing it. To be parallel with the edge on the right it must turn LEFT ~90°; which
      // front sensor fired first during GoToEdge refines that by ±12° (see startManeuverNow).
      //   step 0  turn left 90° ± 12° (gyro)
      //   step 1  verify by creeping forward for up to 1.2 s:
      //             FR void, FL desk → the right corner rides the edge: back 1 cm, Done
      //             FL void          → still angled into the edge: back 2 cm, turn left 15°
      //                                more, verify again (up to 3 corrections, then Failed)
      //             nothing in 1.2 s → parallel but not touching: Done, FollowEdge hunts right
      //   step 2  backing 2 cm      → step 3
      //   step 3  turning left 15°  → step 1
      //   step 4  backing 1 cm      → Done
      if (t > kAlignTimeoutMs) { finishManeuver(ManeuverState::Failed, "timeout"); return; }
      switch (mStep_) {
        case 0: {
          const PrimResult pr = primTick(s, now, l, r);
          if (pr == PrimResult::Failed) { finishManeuver(ManeuverState::Failed, primFail_); return; }
          if (pr == PrimResult::Done) { mStep_ = 1; mStepAt_ = now; l = r = 0; }
          break;
        }
        case 1:
          if (fl) {
            if (++mCount_ > kAlignMaxFixes) { finishManeuver(ManeuverState::Failed, "align"); return; }
            mStep_ = 2;
            primStraight(-2.f, kStraightDuty, true, now);
          } else if (fr) {
            mStep_ = 4;
            primStraight(-1.f, kStraightDuty, true, now);
          } else if (elapsed(now, mStepAt_) > kAlignVerifyMs) {
            finishManeuver(ManeuverState::Done);
            return;
          } else {
            l = r = kCreepDuty;
          }
          break;
        case 2: {
          const PrimResult pr = primTick(s, now, l, r);
          if (pr == PrimResult::Failed) { finishManeuver(ManeuverState::Failed, primFail_); return; }
          if (pr == PrimResult::Done) { mStep_ = 3; primTurn(-15.f, s.heading, now); }
          break;
        }
        case 3: {
          const PrimResult pr = primTick(s, now, l, r);
          if (pr == PrimResult::Failed) { finishManeuver(ManeuverState::Failed, primFail_); return; }
          if (pr == PrimResult::Done) { mStep_ = 1; mStepAt_ = now; }
          break;
        }
        default: {
          const PrimResult pr = primTick(s, now, l, r);
          if (pr != PrimResult::Running) { finishManeuver(ManeuverState::Done); return; }
          break;
        }
      }
      break;
    }

    case Maneuver::FollowEdge: {
      // Edge on the right, bang-bang on the FR sensor. The cliff guard blocks any forward
      // component while FR hangs over the void, so "steer left" is an in-place pivot until FR
      // sees desk again, and "steer right" is a forward arc toward the edge.
      //   FL void → the nose went into the edge: stop, back 1 cm, turn left 15°, resume.
      //   Done when the ToF sees the object (snapshot.objectAhead), Failed on timeout.
      if (t > kFollowTimeoutMs) { finishManeuver(ManeuverState::Failed, "no_object"); return; }
      if (s.objectAhead) { finishManeuver(ManeuverState::Done); return; }
      switch (mStep_) {
        case 0:
          if (fl) {
            lastCliffAt_ = now;
            mStep_ = 1;
            primStraight(-1.f, kStraightDuty, true, now);
          } else if (fr) {
            lastCliffAt_ = now;
            l = -kPivotDuty;
            r = kPivotDuty;
          } else {
            l = 0.5f;
            r = 0.32f;
          }
          break;
        case 1: {
          const PrimResult pr = primTick(s, now, l, r);
          if (pr == PrimResult::Failed) { finishManeuver(ManeuverState::Failed, primFail_); return; }
          if (pr == PrimResult::Done) { mStep_ = 2; primTurn(-15.f, s.heading, now); }
          break;
        }
        default: {
          const PrimResult pr = primTick(s, now, l, r);
          if (pr == PrimResult::Failed) { finishManeuver(ManeuverState::Failed, primFail_); return; }
          if (pr == PrimResult::Done) mStep_ = 0;
          break;
        }
      }
      break;
    }

    case Maneuver::EdgePeek: {
      // Hang the nose over the edge: creep until BOTH front sensors see void. With one corner
      // over, pivot in place so the other corner catches up (pivot left advances the FR corner,
      // pivot right advances the FL corner). Motors stop on Done; the brain backs off later.
      if (t > kEdgePeekTimeoutMs) { finishManeuver(ManeuverState::Failed, "timeout"); return; }
      if (s.tofMm < kTofBlockedMm) { finishManeuver(ManeuverState::Failed, "blocked"); return; }
      if (fl && fr) {
        lastCliffAt_ = now;
        finishManeuver(ManeuverState::Done);
        return;
      }
      if (fl)      { lastCliffAt_ = now; l = -kCreepDuty; r = kCreepDuty; }
      else if (fr) { lastCliffAt_ = now; l = kCreepDuty;  r = -kCreepDuty; }
      else         { l = r = kCreepDuty; }
      break;
    }

    case Maneuver::Dodge: {
      // 5 cm back, fast, then a random turn of about 30° either way.
      const PrimResult pr = primTick(s, now, l, r);
      if (pr == PrimResult::Failed) { finishManeuver(ManeuverState::Failed, primFail_); return; }
      if (pr == PrimResult::Done) {
        if (mStep_ == 0) {
          mStep_ = 1;
          const float deg = rndBetween(22.f, 38.f);
          primTurn((rnd() & 1u) ? deg : -deg, s.heading, now);
        } else {
          finishManeuver(ManeuverState::Done);
          return;
        }
      }
      break;
    }

    case Maneuver::Wiggle: {
      // Both wheels forward/backward flipping every 30 ms. Allowed in the air: it is the protest.
      const uint32_t dur = mRunParam_ > 0.f ? (uint32_t)mRunParam_ : kWiggleDefaultMs;
      if (t >= dur) { finishManeuver(ManeuverState::Done); return; }
      if (elapsed(now, mStepAt_) >= kWiggleFlipMs) {
        mStepAt_ = now;
        mCount_ ^= 1u;
      }
      l = r = mCount_ ? -kWiggleDuty : kWiggleDuty;
      break;
    }

    case Maneuver::Wander: {
      // Random legs for param seconds: forward 0.4 for 0.5–1.5 s, then a small random turn.
      // A front cliff or an object ahead ends the leg early: back 3 cm, turn 60–150° away.
      //   step 0 new leg   step 1 driving   step 2 backing off   step 3 turning
      const uint32_t dur = (uint32_t)((mRunParam_ > 0.f ? mRunParam_ : kWanderDefaultS) * 1000.f);
      if (t >= dur) { finishManeuver(ManeuverState::Done); return; }
      switch (mStep_) {
        case 0: {
          const float secs = rndBetween(0.5f, 1.5f);
          const float cm = secs * MOTION_CM_PER_S * speedFraction(kWanderDuty);
          primStraight(cm, kWanderDuty, true, now);
          mStep_ = 1;
          mCount_ = 0;
          break;
        }
        case 1: {
          if (s.objectAhead) {
            mStep_ = 2;
            mCount_ = 1;
            primStraight(-3.f, kStraightDuty, true, now);
            break;
          }
          const PrimResult pr = primTick(s, now, l, r);
          if (pr == PrimResult::Failed) {          // front cliff
            lastCliffAt_ = now;
            mStep_ = 2;
            mCount_ = 1;
            primStraight(-3.f, kStraightDuty, true, now);
          } else if (pr == PrimResult::Done) {
            mStep_ = 3;
            const float deg = rndBetween(15.f, 75.f);
            primTurn((rnd() & 1u) ? deg : -deg, s.heading, now);
          }
          break;
        }
        case 2: {
          const PrimResult pr = primTick(s, now, l, r);
          // Done, or Failed on a rear cliff while backing: turn away. With the rear sensor
          // over the void applyDrive() first creeps forward until it sees desk again, so the
          // caster does not swing over the edge during the spin.
          if (pr != PrimResult::Running) {
            mStep_ = 3;
            const float deg = rndBetween(60.f, 150.f);
            primTurn((rnd() & 1u) ? deg : -deg, s.heading, now);
          }
          break;
        }
        default: {
          const PrimResult pr = primTick(s, now, l, r);
          if (pr != PrimResult::Running) mStep_ = 0;
          break;
        }
      }
      break;
    }

    default:
      finishManeuver(ManeuverState::Failed, "unknown_maneuver");
      return;
  }

  mCmdL_ = l;
  mCmdR_ = r;
}

// ============================================================================ safety + motors

void MotionController::applyDrive(float l, float r, const SensorSnapshot& s) {
  const bool immobile = s.lifted || s.flipped || s.freeFall;

  // Age of the cliff data. millis() is read here and not taken from the loop's `now`: the sensor
  // task may have published after `now` was sampled, and elapsed() would wrap on a newer s.t.
  const bool stale = elapsed(millis(), s.t) > kSnapshotMaxAgeMs;
  if (!stale) {
    snapStale_ = false;
  } else if (!snapStale_ && (l != 0.f || r != 0.f || mRun_ != Maneuver::None)) {
    snapStale_ = true;   // log once per outage, and only when it really stopped something
    log_w("motion: sensor data is stale, wheels stopped");
  }

  bool tripped = false;                // a safety stop: brake instead of coasting
  if (wheelsLocked()) {
    // Wheels switched off in the settings, or a firmware update is being written: nothing
    // moves, Wiggle included.
    l = r = 0;
    if (mRun_ != Maneuver::None) finishManeuver(ManeuverState::Failed, "wheels_off");
  } else if (stale && mRun_ != Maneuver::Wiggle) {
    tripped = true;
    // Blind: nothing may move the robot across the desk. Wiggle has no net travel and keeps
    // going. A direct drive() request is only held at zero, it resumes with fresh data.
    l = r = 0;
    if (mRun_ != Maneuver::None) finishManeuver(ManeuverState::Failed, "stale_sensors");
  } else if (immobile) {
    if (mRun_ != Maneuver::Wiggle && !testActive_) {   // the wheel test runs in the hand
      l = r = 0;
      if (mRun_ != Maneuver::None) finishManeuver(ManeuverState::Failed, "not_on_desk");
      if (driveActive_) {
        driveActive_ = false;
        portENTER_CRITICAL(&mux_);
        driveRequested_ = false;
        portEXIT_CRITICAL(&mux_);
      }
    }
  } else {
    // Cliff guard: no forward component over a front void, no reverse over a rear void.
    // Pure spins (l = -r) have no forward component and stay allowed while the rear sensor sees
    // desk. The robot pivots on the wheel axle at the front, so with the rear over the void a
    // spin can swing the trailing caster off the desk.
    const bool front = s.cliff[0] || s.cliff[1];
    const float fwd = (l + r) * 0.5f;
    const bool spin = fabsf(fwd) <= 0.01f && (l != 0.f || r != 0.f);
    const bool blocked = (front && fwd > 0.01f) || (s.cliff[2] && fwd < -0.01f);
    if (blocked) {
      l = r = 0;
      tripped = true;
      lastCliffAt_ = s.t;
      if (mRun_ != Maneuver::None && !isCliffSignalManeuver(mRun_)) {
        finishManeuver(ManeuverState::Failed, "cliff");
      }
    } else if (spin && s.cliff[2] && mRun_ != Maneuver::Wiggle) {
      lastCliffAt_ = s.t;
      if (mRun_ != Maneuver::None && !front && s.tofMm >= kTofBlockedMm) {
        // Pull the caster back onto the desk first; the turn goes on once the rear is clear.
        l = r = kCreepDuty;
        if (prim_ == Prim::Turn) primStartAt_ = millis();   // the turn clock starts after the creep
      } else {
        // Void or an obstacle in front as well, or a manual spin: no safe move from here.
        l = r = 0;
        tripped = true;
        if (mRun_ != Maneuver::None) finishManeuver(ManeuverState::Failed, "rear_void");
      }
    }
  }

  // A safety stop out of a movement brakes (both inputs high) for CLIFF_BRAKE_MS instead of
  // letting the wheels coast towards the edge, then releases the motors.
  const uint32_t t = millis();
  if (tripped && (lastL_ != 0.f || lastR_ != 0.f)) brakeArmed_ = true;
  if (l != 0.f || r != 0.f) brakeArmed_ = braking_ = false;
  if (l != lastL_ || r != lastR_) {
    if (brakeArmed_) {
      motors_->brake();
      braking_ = true;
      brakeArmed_ = false;
      brakeUntil_ = t + CLIFF_BRAKE_MS;
    } else {
      motors_->drive(l, r);
    }
    lastL_ = l;
    lastR_ = r;
  }
  if (braking_ && (int32_t)(t - brakeUntil_) >= 0) {
    motors_->stop();
    braking_ = false;
  }
  const bool on = (l != 0.f) || (r != 0.f);
  if (on != motorsOn_) {
    motorsOn_ = on;
    sensors_->setMotorsBusy(on);
  }
}

// ============================================================================ random

uint32_t MotionController::rnd() {
  lcg_ = lcg_ * 1664525u + 1013904223u;
  return lcg_ >> 8;
}

float MotionController::rndUnit() {
  return (float)(rnd() & 0xFFFFFFu) * (1.0f / 16777216.0f);
}

float MotionController::rndBetween(float lo, float hi) {
  return lo + rndUnit() * (hi - lo);
}

}  // namespace troll
