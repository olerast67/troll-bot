#pragma once
// Troll Bot — SensorHub: owns every sensor driver, runs the 100 Hz sensor task, fuses
// readings into a SensorSnapshot and posts edge events to the EventBus.
#include <Arduino.h>
#include "config.h"
#include "core/types.h"
#include "imu.h"
#include "touch.h"
#include "cliff.h"
#include "mic.h"
#include "battery.h"
#include "tof.h"
#include "radar.h"

namespace troll {

// Things inside the shell that the microphone hears. The wheels are reported by setMotorsBusy().
enum class NoiseSource : uint8_t { Audio = 0, Servos, _Count };

class SensorHub {
 public:
  // Initialises every driver. The power switch is on the bottom, so at power-on the robot is in
  // somebody's hand: with an IMU this waits (a few seconds at most) until the robot rests on the
  // desk, then calibrates the gyro and the automatic (threshold 0) cliff sensors. If the robot
  // does not come to rest in time the calibrations are made up for by the sensor task at the
  // first rest; until then the uncalibrated cliff sensors report an edge (wheels blocked).
  // Blocking 1..8 s. Returns false only if the IMU is missing (the robot is blind without it).
  bool begin(Settings& cfg);
  void startTask();

  SensorSnapshot snapshot() const;      // thread-safe copy, any task
  void setMotorsBusy(bool b);           // motion task → detectors ignore our own driving
  // Audio / motion tasks: the robot is making noise itself. While any source is on (and a
  // moment after) the microphone is muted: no Clap / Loud / Talking, envelope and peak read 0.
  void setSelfNoise(NoiseSource src, bool on);
  // Blocking, robot on the desk. The accepted thresholds are written to Settings::cliffThreshold
  // (the caller persists them); a rejected sensor gets 0 there = automatic.
  // Both calibrations are refused (false, nothing measured) while the wheels turn: they would
  // sample a moving robot and stall the sensor task the cliff guard depends on.
  bool calibrateCliff();
  bool recalibrateTouch();              // blocking
  // Parks the sensor task for good. Only for main.cpp right before deep sleep, so that nobody
  // else reads the touch pads while Power arms the wake threshold.
  void stopTask();
  void resetHeading();                  // "the owner is where I am facing now"

  bool imuOk() const { return imu_.ok(); }
  bool tofOk() const { return tof_.ok(); }
  bool radarOk() const { return radar_.ok(); }
  // Thresholds in use right now (Settings::cliffThreshold holds the user's choice, 0 = automatic).
  // 0 = that sensor has no valid threshold and reports an edge.
  uint16_t cliffThresholdNow(uint8_t i) const { return cliff_.threshold(i); }
  // The cliff sensors cannot be trusted: one is not calibrated, or all three see "void" while
  // the robot plainly rests on something. The wheels are blocked by the cliff flags; "lifted"
  // is not reported. Fix: put the robot on the desk and calibrate the edge sensors.
  // Always false on the Lite build (no edge sensors).
  bool cliffFault() const { return restFault_ || !cliff_.allCalibrated(); }
  bool batteryPresent() const { return batt_.present(); }
  CliffSensors& cliff() { return cliff_; }
  TouchPads&    touch() { return touch_; }
  // Diagnostics (self-test). Plain reads of values the sensor task owns: good enough to print.
  void     imuBias(float& bx, float& by, float& bz) const { imu_.bias(bx, by, bz); }
  uint32_t radarFrames() const { return radar_.frames(); }

 private:
  static void taskEntry(void* self);
  void loop();
  void fuse(uint32_t now, float dtS);
  void detectEvents(uint32_t now);
  bool serviceRequests();               // calibration requests from other tasks; true if it blocked
  void storeCliffThresholds();          // accepted thresholds → cfg_->cliffThreshold
  void publish();                       // snap_ → shared_ under mux_
  bool imuQuiet(const ImuSample& s, uint32_t now);   // stillness that does not depend on the gyro bias
  bool waitForRest(uint32_t timeoutMs);           // begin() only, blocking
  void applySettings();                 // picks up touch / cliff settings changed by the panel
  bool autoCalibrateCliff(uint32_t now);          // true if it blocked

  TaskHandle_t  taskHandle_ = nullptr;
  volatile bool cliffCalReq_ = false, touchCalReq_ = false, headingResetReq_ = false;
  volatile bool calRefused_ = false, stopReq_ = false, stopped_ = false;

  Settings*    cfg_ = nullptr;
  Imu          imu_;
  TouchPads    touch_;
  CliffSensors cliff_;
  Mic          mic_;
  Battery      batt_;
  Tof          tof_;
  Radar        radar_;

  SensorSnapshot snap_;                 // working copy (sensor task only)
  SensorSnapshot shared_;               // published copy, guarded by mux_
  mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  volatile bool motorsBusy_ = false;

  // detector state
  float    shakeEnergy_ = 0;
  uint32_t lowGSince_ = 0;
  uint32_t liftedSince_ = 0;
  uint32_t ownerLastSeen_ = 0;
  uint32_t buttonDownAt_ = 0;
  bool     prevFakeButton_ = false, buttonLongSent_ = false;
  bool     prevTouch_[TOUCH_COUNT] = {false, false, false};
  bool     touchLongSent_ = false;
  bool     prevCliffFront_ = false, prevCliffRear_ = false;
  bool     prevOwner_ = false, prevNear_ = false, prevLean_ = false, prevObject_ = false;
  bool     prevLoud_ = false, prevTalk_ = false, prevSilent_ = true;
  bool     prevLow_ = false, prevCrit_ = false, prevCharging_ = false;
  uint32_t lastBumpAt_ = 0;
  // more detector state
  uint32_t stillSince_ = 0, lastStillAt_ = 0;
  uint32_t landedAt_ = 0, liftedAt_ = 0, lastLiftedAt_ = 0;
  uint32_t liftJoltAt_ = 0;             // Lite: the jolt that may be the start of a lift, 0 = none
  float    impactG_ = 0, bumpG_ = 0;
  bool     bumpPending_ = false;
  bool     prevShaking_ = false, prevFreeFall_ = false, prevFlipped_ = false, prevLifted_ = false;
  uint32_t touchPressAt_[TOUCH_COUNT] = {0, 0, 0};
  uint32_t leanSince_ = 0, unleanSince_ = 0;
  uint16_t lastOwnerDist_ = 0;
  bool     btnRaw_ = false;
  uint32_t btnRawAt_ = 0;

  // stillness without the bias: lowest / highest raw gyro rate (0..2) and acceleration (3..5)
  // of the current quiet run
  float    runLo_[6] = {0, 0, 0, 0, 0, 0};
  float    runHi_[6] = {0, 0, 0, 0, 0, 0};
  uint32_t runSince_ = 0;               // 0 = no run yet
  // self-made noise and motion
  volatile bool noise_[(uint8_t)NoiseSource::_Count] = {false, false};
  uint32_t lastNoiseAt_ = 0, lastMotorsAt_ = 0;
  // cliff plausibility and automatic calibration
  volatile bool restFault_ = false;     // all three see void while the robot rests
  uint32_t restSince_ = 0;              // resting upright on a surface since, 0 = not resting
  uint32_t voidRestSince_ = 0;          // ...with all three cliff sensors seeing void
  uint32_t movingSince_ = 0;
  bool     cliffRecalWanted_ = false;
  uint32_t cliffCalAt_ = 0, cliffCalRest_ = 0, cliffCalRetryMs_ = 0;
  // settings as last applied
  uint16_t cliffCfgSeen_[CLIFF_COUNT] = {0, 0, 0};
  uint16_t touchPctSeen_ = TOUCH_THRESHOLD_PCT;
};

}  // namespace troll
