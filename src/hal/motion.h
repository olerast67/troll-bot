#pragma once
// Troll Bot — MotionController: implements IMotion. Runs its own 50 Hz task that
//   * eases every servo towards its target (no linear moves — ease-in-out),
//   * plays gestures (small choreographies over the servos),
//   * runs maneuvers (closed-loop driving on cliff sensors, gyro heading and ToF),
//   * enforces safety: never drive off the desk, motors off when lifted / flipped / falling.
#include <Arduino.h>
#include "config.h"
#include "core/types.h"
#include "core/robot_api.h"
#include "motors.h"
#include "servos.h"
#include "sensors.h"

namespace troll {

class MotionController : public IMotion {
 public:
  void begin(Motors& motors, Servos& servos, SensorHub& sensors);
  void startTask();

  // IMotion
  void drive(float left, float right) override;
  void stop() override;
  bool startManeuver(Maneuver m, float param = 0) override;
  ManeuverState maneuverState() const override { return mState_; }
  void cancelManeuver() override;
  void head(float pos, uint16_t ms = 400) override;
  void paw(float pos, uint16_t ms = 300) override;
  void jaw(float pos, uint16_t ms = 150) override;
  void ears(float left, float right, uint16_t ms = 300) override;
  void tail(float pos, uint16_t ms = 300) override;
  void gesture(Gesture g) override;
  bool gestureBusy() const override { return gesture_ != Gesture::None; }
  void relax() override;
  void setOwnerHeading(float deg) override { ownerHeading_ = deg; }

  // Direct servo test hook for the web panel (degrees).
  void rawServo(uint8_t ch, float deg);

  // The "wheels" setting, enforced at the bottom: while false the motors never get a duty,
  // every maneuver (Wiggle included) is refused and a running one fails. Any task.
  // The Lite build has no wheels: the flag stays false whatever the settings say.
  void setWheelsEnabled(bool on) { wheelsEnabled_ = on && HAS_WHEELS; }
  bool wheelsEnabled() const { return wheelsEnabled_; }
  // Optional veto asked before the wheels move (main.cpp passes "a firmware update is
  // running"). The function must be cheap and callable from any task.
  void setInhibit(bool (*fn)()) { inhibit_ = fn; }
  // Self-test hook: the wheels turn at the given duty (-1..1 per side) for `ms` (at most
  // 1000), also while the robot is lifted: that is where the wheel test is meant to run.
  // Refused (false) while the wheels are switched off or a firmware update runs. On the desk
  // the cliff guard applies as usual; stale sensor data stops the wheels as usual. Any task.
  bool testWheels(float left, float right, uint16_t ms);

 private:
  struct Axis {          // one servo, eased
    float from = 0, to = 0, cur = 0;   // logical units
    uint32_t startAt = 0, ms = 0;
    bool active = false;
  };
  // Brain-facing request slot for one axis (written under mux_, consumed by the task).
  struct AxisReq {
    float    target = 0;
    uint16_t ms = 0;
    bool     pending = false;
  };
  // A driving primitive the maneuvers are composed of (task only).
  enum class Prim : uint8_t { None = 0, Straight, Turn, Hold };
  enum class PrimResult : uint8_t { Running = 0, Done, Failed };

  static void taskEntry(void* self);
  void loop();
  void tickServos(uint32_t now);
  void tickGesture(uint32_t now);
  void tickManeuver(const SensorSnapshot& s, uint32_t now);
  void setAxis(Axis& a, float target, uint16_t ms, uint32_t now);
  void applyDrive(float l, float r, const SensorSnapshot& s);
  void finishManeuver(ManeuverState st, const char* reason = nullptr);

  // --- task-side helpers
  void     consumeRequests(uint32_t now);
  int32_t  gestureStep(uint32_t now);                    // applies step gStep_, returns hold ms or -1
  void     startManeuverNow(Maneuver m, float param, const SensorSnapshot& s, uint32_t now);
  void     primStraight(float cm, float duty, bool cliffGuard, uint32_t now);
  void     primTurn(float deltaDeg, float heading, uint32_t now);
  void     primHold(uint32_t ms, uint32_t now);
  PrimResult primTick(const SensorSnapshot& s, uint32_t now, float& l, float& r);
  float    ownerRelDeg(float heading) const;
  float    logicalToDeg(uint8_t ch, float v) const;
  float    degToLogical(uint8_t ch, float deg) const;
  uint32_t rnd();                                        // LCG, task only
  float    rndUnit();
  float    rndBetween(float lo, float hi);
  void     poseNeutral(uint16_t ms, uint32_t now);
  void     setHead(float v, uint16_t ms, uint32_t now)  { setAxis(axes_[SRV_HEAD], v, ms, now); }
  void     setPaw(float v, uint16_t ms, uint32_t now)   { setAxis(axes_[SRV_PAW], v, ms, now); }
  void     setJaw(float v, uint16_t ms, uint32_t now)   { setAxis(axes_[SRV_JAW], v, ms, now); }
  void     setEars(float l, float r, uint16_t ms, uint32_t now) {
    setAxis(axes_[SRV_EAR_L], l, ms, now);
    setAxis(axes_[SRV_EAR_R], r, ms, now);
  }
  void     setTail(float v, uint16_t ms, uint32_t now)  { setAxis(axes_[SRV_TAIL], v, ms, now); }

  Motors*    motors_ = nullptr;
  Servos*    servos_ = nullptr;
  SensorHub* sensors_ = nullptr;
  mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;

  Axis axes_[SERVO_COUNT];             // HEAD, PAW, JAW, EAR_L, EAR_R, TAIL in logical units
  uint32_t lastServoMove_ = 0;
  bool     relaxed_ = true;
  float    written_[SERVO_COUNT] = {-1000, -1000, -1000, -1000, -1000, -1000};   // last degrees sent
  float    breathAmp_ = 0;             // idle head breathing amplitude, ramps 0..2°
  SensorSnapshot snap_;                // copy taken once per tick (task only)

  // requests from the brain / panel (all under mux_)
  AxisReq  axisReq_[SERVO_COUNT];
  float    rawReqDeg_[SERVO_COUNT] = {0, 0, 0, 0, 0, 0};
  uint8_t  rawReqMask_ = 0;
  bool     gestureReqPending_ = false;
  bool     mReqPending_ = false;
  bool     mCancelPending_ = false;
  bool     relaxReq_ = false;

  // wheels
  float reqL_ = 0, reqR_ = 0;          // requested by brain (drive) or maneuver
  bool  driveRequested_ = false;
  uint32_t driveAt_ = 0;               // drive() timestamp: a stale request expires
  float driveL_ = 0, driveR_ = 0;      // task-side copy of the brain's direct drive
  bool  driveActive_ = false;
  float lastL_ = 0, lastR_ = 0;        // last values sent to the motors
  bool  motorsOn_ = false;
  bool  snapStale_ = false;            // the snapshot is too old to drive on (task only)
  volatile bool wheelsEnabled_ = HAS_WHEELS != 0;
  bool (*volatile inhibit_)() = nullptr;
  bool  wheelsLocked() const { return !HAS_WHEELS || !wheelsEnabled_ || (inhibit_ != nullptr && inhibit_()); }
  // active braking after a safety stop (task only)
  bool     brakeArmed_ = false, braking_ = false;
  uint32_t brakeUntil_ = 0;
  bool     servoNoise_ = false;        // what was last reported to SensorHub::setSelfNoise
  // wheel test (self-test): request under mux_, the rest task only
  bool     testReq_ = false;
  float    testReqL_ = 0, testReqR_ = 0;
  uint16_t testReqMs_ = 0;
  bool     testActive_ = false;
  float    testL_ = 0, testR_ = 0;
  uint32_t testUntil_ = 0;
  const char* primFail_ = "unknown";   // why the last driving primitive failed

  // gestures
  Gesture  gesture_ = Gesture::None;   // brain-facing; None = idle
  Gesture  gRun_ = Gesture::None;      // the one the task is playing
  uint8_t  gStep_ = 0;
  uint32_t gStepAt_ = 0;
  uint32_t gHold_ = 0;
  bool     gStart_ = false;
  float    gScratch_[SERVO_COUNT] = {0, 0, 0, 0, 0, 0};   // per-gesture scratch (poses to return to)

  // maneuvers
  Maneuver      m_ = Maneuver::None;   // brain-facing id of the last requested maneuver
  ManeuverState mState_ = ManeuverState::Idle;
  float         mParam_ = 0;
  Maneuver      mRun_ = Maneuver::None;   // the one the task is executing
  float         mRunParam_ = 0;
  uint8_t       mStep_ = 0;
  uint8_t       mCount_ = 0;           // generic per-maneuver counter (corrections, legs)
  uint32_t      mStartAt_ = 0, mStepAt_ = 0;
  float         mHeading0_ = 0, mTargetHeading_ = 0;
  float         mCmdL_ = 0, mCmdR_ = 0;   // wheel command produced by the running maneuver
  float         ownerHeading_ = 0;
  uint32_t      lastCliffAt_ = 0;
  uint8_t       edgeFirst_ = 2;        // which front sensor fired first in GoToEdge: 0 FL, 1 FR, 2 both
  uint32_t      edgeAt_ = 0;

  // driving primitive
  Prim     prim_ = Prim::None;
  float    primDuty_ = 0;              // signed for Straight (+ forward), magnitude for Turn
  uint32_t primStartAt_ = 0, primMs_ = 0;
  float    primTarget_ = 0;            // absolute heading for Turn
  bool     primCliffGuard_ = true;
  bool     primGyro_ = true;

  uint32_t lcg_ = 0x2545F491u;
};

}  // namespace troll
