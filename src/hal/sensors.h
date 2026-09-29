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

class SensorHub {
 public:
  // Initialises every driver, calibrates the gyro and (if thresholds are 0) the cliff sensors.
  // Blocking ~1 s. Robot must stand still on the desk, facing the owner.
  // Returns false only if the IMU is missing (the robot is blind without it).
  bool begin(Settings& cfg);
  void startTask();

  SensorSnapshot snapshot() const;      // thread-safe copy, any task
  void setMotorsBusy(bool b);           // motion task → shake detector ignores our own driving
  void calibrateCliff();                // blocking, robot on the desk
  void recalibrateTouch();              // blocking
  void resetHeading();                  // "the owner is where I am facing now"

  bool imuOk() const { return imu_.ok(); }
  bool tofOk() const { return tof_.ok(); }
  bool radarOk() const { return radar_.ok(); }
  CliffSensors& cliff() { return cliff_; }
  TouchPads&    touch() { return touch_; }

 private:
  static void taskEntry(void* self);
  void loop();
  void fuse(uint32_t now, float dtS);
  void detectEvents(uint32_t now);
  bool serviceRequests();               // calibration requests from other tasks; true if it blocked
  void storeCliffThresholds();          // computed thresholds → cfg_->cliffThreshold
  void publish();                       // snap_ → shared_ under mux_

  TaskHandle_t  taskHandle_ = nullptr;
  volatile bool cliffCalReq_ = false, touchCalReq_ = false, headingResetReq_ = false;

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
  float    impactG_ = 0, bumpG_ = 0;
  bool     bumpPending_ = false;
  bool     prevShaking_ = false, prevFreeFall_ = false, prevFlipped_ = false, prevLifted_ = false;
  uint32_t touchPressAt_[TOUCH_COUNT] = {0, 0, 0};
  uint32_t leanSince_ = 0, unleanSince_ = 0;
  uint16_t lastOwnerDist_ = 0;
  bool     btnRaw_ = false;
  uint32_t btnRawAt_ = 0;
};

}  // namespace troll
