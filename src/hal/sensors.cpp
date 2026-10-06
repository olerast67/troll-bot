// Troll Bot — SensorHub: owns every sensor driver, runs the 100 Hz sensor task, fuses
// readings into a SensorSnapshot and posts edge events to the EventBus.
//
// Conventions produced here (robot frame: x forward, y left, z up):
//   heading  integrated gyro yaw, degrees, + = turned right (clockwise from above), 0 = boot
//   pitch    + = nose up;   roll  + = leaning right (left side up)
#include "sensors.h"
#include "event_bus.h"

namespace troll {

namespace {
constexpr float    RAD_TO_DEG_F        = 57.2957795f;
constexpr float    STILL_ACCEL_TOL_G   = 0.08f;   // each acceleration axis stays within this span
constexpr float    STILL_ACCEL_BAND_G  = 0.20f;   // ...and |g| this close to 1 g (allows sensor offset)
constexpr float    STILL_MAX_RAW_DPS   = 25.0f;   // a steady raw rate above any possible bias is a turn
constexpr uint32_t STILL_RUN_MIN_MS    = 200;     // steady this long before it counts as still
constexpr uint32_t STILL_SETTLE_MS     = 1000;    // still this long before the bias tracker runs
constexpr float    ON_DESK_MIN_AZ      = 0.70f;   // resting the right way up (tilt below 45 deg)
constexpr uint32_t BOOT_REST_MS        = 1500;    // begin(): at rest this long = put down
constexpr uint32_t BOOT_REST_TIMEOUT_MS = 6000;   // begin(): give up waiting, calibrate later
constexpr uint32_t CLIFF_CAL_REST_MS   = 2000;    // automatic cliff calibration needs this much rest
constexpr uint32_t CLIFF_CAL_RETRY_MS  = 3000;    // first retry on the same spot; doubles up to...
constexpr uint32_t CLIFF_CAL_RETRY_MAX_MS = 60000;
constexpr uint32_t CLIFF_FAULT_REST_MS = 5000;    // all void but resting this long = sensors are wrong
constexpr uint32_t CLIFF_FAULT_MOVE_MS = 400;     // moving this long ends the fault (picked up for real)
constexpr uint32_t MIC_SELF_NOISE_HOLD_MS = 400;  // mic stays muted this long after our own noise
constexpr uint32_t RADAR_SELF_MOTION_HOLD_MS = 1500;   // radar verdict frozen this long after driving
constexpr uint32_t STILL_RECENT_MS     = 100;     // a bump must hit a robot that was still this recently
constexpr uint32_t LIFT_CONFIRM_MS     = 150;
constexpr uint32_t BUMP_RATE_MS        = 1000;
constexpr uint32_t PUTDOWN_BUMP_MS     = 300;     // an impact this soon after "lifted" is a rough put-down
constexpr uint32_t LANDING_QUIET_MS    = 1000;    // no shake / bump this long after a landing
constexpr uint32_t LEAN_CONFIRM_MS     = 200;     // a face stays; a passing hand does not
constexpr uint32_t LEAN_RELEASE_MS     = 300;
constexpr uint16_t LEAN_RELEASE_MM     = TOF_LEAN_IN_MM + 40;
constexpr uint32_t BUTTON_DEBOUNCE_MS  = 30;
constexpr uint32_t CAL_WAIT_MS         = 3000;    // how long a caller waits for the sensor task
constexpr uint32_t CAL_POLL_MS         = 20;

inline uint32_t nz(uint32_t t) { return t ? t : 1; }   // timestamps use 0 as "not set"

const Ev TOUCH_PRESS[TOUCH_COUNT]   = {Ev::TouchHead, Ev::TouchBack, Ev::TouchNose};
const Ev TOUCH_RELEASE[TOUCH_COUNT] = {Ev::TouchHeadRelease, Ev::TouchBackRelease, Ev::TouchNoseRelease};
}  // namespace

// ------------------------------------------------------------------ setup

bool SensorHub::begin(Settings& cfg) {
  cfg_ = &cfg;
  pinMode(PIN_FAKE_BUTTON, INPUT_PULLUP);

  const bool imuOk = imu_.begin();
  mic_.begin();
  batt_.begin();
  const bool tofOk = tof_.begin();
  radar_.begin();

  // The real power switch is underneath: right now the robot is most likely in a hand. Nothing
  // that needs the desk (cliff baseline, gyro bias) or free pads (touch baseline) is measured
  // before it has been put down.
  bool rested = true;
  if (imuOk) {
    log_i("sensors: waiting for the robot to be put down (up to %u ms)", (unsigned)BOOT_REST_TIMEOUT_MS);
    rested = waitForRest(BOOT_REST_TIMEOUT_MS);
    if (rested) {
      log_i("sensors: calibrating gyro (%u samples), keep the robot still", (unsigned)IMU_GYRO_CAL_SAMPLES);
      imu_.calibrateGyro(IMU_GYRO_CAL_SAMPLES);   // if rejected, the bias tracker takes over at rest
    } else {
      log_w("sensors: the robot did not come to rest — gyro and cliff calibration postponed to the first rest");
    }
  }
  touch_.begin(cfg.touchThresholdPct);
  touchPctSeen_ = cfg.touchThresholdPct;
  // Settings::cliffThreshold stays what the user chose (0 = automatic): it is never overwritten
  // with the values of this particular boot, only by an explicit calibrateCliff().
  cliff_.begin(cfg.cliffThreshold, rested);
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) cliffCfgSeen_[i] = cfg.cliffThreshold[i];
  restFault_ = false;
  cliffRecalWanted_ = false;
  restSince_ = voidRestSince_ = movingSince_ = 0;
  cliffCalAt_ = cliffCalRest_ = 0;
  cliffCalRetryMs_ = CLIFF_CAL_RETRY_MS;

  log_i("sensors: imu %s | tof %s | radar decided after %u ms | cliff %s | battery %s (%.2f V, %u%%)",
        imuOk ? "ok" : "MISSING", tofOk ? "ok" : "MISSING", (unsigned)RADAR_TIMEOUT_MS,
        cliff_.allCalibrated() ? "ok" : "NOT CALIBRATED, wheels blocked", batt_.present() ? "ok" : "not connected",
        batt_.volts(), batt_.percent());

  snap_ = SensorSnapshot{};
  // Without a battery on the divider the pin reads noise; publish 0 V ("no battery") so nobody
  // mistakes it for an empty cell.
  snap_.vbat     = batt_.present() ? batt_.volts() : 0.0f;
  snap_.battPct  = batt_.percent();
  snap_.charging = batt_.charging();
  snap_.still    = true;
  snap_.t        = millis();
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) snap_.cliffRaw[i] = cliff_.raw(i);
  for (uint8_t i = 0; i < TOUCH_COUNT; i++) snap_.touchRaw[i] = touch_.raw(i);

  // Edge detectors start from the current state so boot does not spray events.
  prevCharging_ = batt_.charging();
  prevLow_ = prevCrit_ = false;
  prevSilent_ = true;
  prevOwner_ = prevNear_ = prevLean_ = prevObject_ = false;
  publish();
  return imuOk;
}

void SensorHub::startTask() {
  if (taskHandle_ != nullptr) return;
  if (xTaskCreatePinnedToCore(taskEntry, "sensors", TASK_SENSORS_STACK, this, TASK_PRIO_SENSORS, &taskHandle_,
                              CORE_REALTIME) != pdPASS) {
    taskHandle_ = nullptr;
    log_e("sensors: task creation failed");
  }
}

void SensorHub::stopTask() {
  if (taskHandle_ == nullptr || xTaskGetCurrentTaskHandle() == taskHandle_) return;
  stopReq_ = true;                      // the task parks itself between two ticks (no bus held)
  for (uint8_t i = 0; i < 10 && !stopped_; i++) vTaskDelay(pdMS_TO_TICKS(10));
  if (!stopped_) log_w("sensors: task did not park in time");
}

void SensorHub::taskEntry(void* self) {
  static_cast<SensorHub*>(self)->loop();
  vTaskDelete(nullptr);
}

void SensorHub::loop() {
  const TickType_t period = pdMS_TO_TICKS(1000 / TASK_SENSORS_HZ);
  TickType_t last = xTaskGetTickCount();
  uint32_t prev = millis();
  for (;;) {
    vTaskDelayUntil(&last, period);
    if (stopReq_) {
      stopped_ = true;
      vTaskSuspend(nullptr);            // deep sleep follows; never resumed
    }
    applySettings();
    bool blocked = serviceRequests();
    if (!blocked) blocked = autoCalibrateCliff(millis());
    if (blocked) {
      last = xTaskGetTickCount();   // do not "catch up" after a blocking calibration
      prev = millis();
    }
    const uint32_t now = millis();
    float dt = (float)(now - prev) * 0.001f;
    prev = now;
    if (dt < 0.001f) dt = 0.001f;
    if (dt > 0.05f) dt = 0.05f;
    fuse(now, dt);
    detectEvents(now);
    publish();
  }
}

void SensorHub::publish() {
  portENTER_CRITICAL(&mux_);
  shared_ = snap_;
  portEXIT_CRITICAL(&mux_);
}

SensorSnapshot SensorHub::snapshot() const {
  SensorSnapshot copy;
  portENTER_CRITICAL(&mux_);
  copy = shared_;
  portEXIT_CRITICAL(&mux_);
  return copy;
}

void SensorHub::setMotorsBusy(bool b) { motorsBusy_ = b; }

void SensorHub::setSelfNoise(NoiseSource src, bool on) {
  const uint8_t i = (uint8_t)src;
  if (i < (uint8_t)NoiseSource::_Count) noise_[i] = on;
}

// ------------------------------------------------------------------ rest detection

// "Not being moved", decided without the gyro bias estimate: a quiet run lasts as long as every
// raw gyro rate stays within a span of IMU_STILL_GYRO_DPS and every acceleration axis within
// STILL_ACCEL_TOL_G. A constant offset (a wrong or missing bias, an accelerometer that reads
// 1.05 g) does not matter; the slow wander and the tremor of a hand do end the run.
// Must be called once per IMU sample.
bool SensorHub::imuQuiet(const ImuSample& s, uint32_t now) {
  float b[3];
  imu_.bias(b[0], b[1], b[2]);
  const float v[6] = {s.gx + b[0], s.gy + b[1], s.gz + b[2], s.ax, s.ay, s.az};

  bool steady = runSince_ != 0;
  float lo[6] = {0, 0, 0, 0, 0, 0}, hi[6] = {0, 0, 0, 0, 0, 0};
  for (uint8_t i = 0; i < 6 && steady; i++) {
    lo[i] = v[i] < runLo_[i] ? v[i] : runLo_[i];
    hi[i] = v[i] > runHi_[i] ? v[i] : runHi_[i];
    if (hi[i] - lo[i] > (i < 3 ? IMU_STILL_GYRO_DPS : STILL_ACCEL_TOL_G)) steady = false;
  }
  if (!steady) {                        // moved: a new run starts from this sample
    for (uint8_t i = 0; i < 6; i++) runLo_[i] = runHi_[i] = v[i];
    runSince_ = nz(now);
    return false;
  }
  for (uint8_t i = 0; i < 6; i++) {
    runLo_[i] = lo[i];
    runHi_[i] = hi[i];
  }
  if (now - runSince_ < STILL_RUN_MIN_MS) return false;

  const float gmag = sqrtf(s.ax * s.ax + s.ay * s.ay + s.az * s.az);
  return fabsf(gmag - 1.0f) < STILL_ACCEL_BAND_G && fabsf(v[0]) < STILL_MAX_RAW_DPS &&
         fabsf(v[1]) < STILL_MAX_RAW_DPS && fabsf(v[2]) < STILL_MAX_RAW_DPS;
}

bool SensorHub::waitForRest(uint32_t timeoutMs) {
  const uint32_t start = millis();
  uint32_t restAt = 0;
  runSince_ = 0;
  for (;;) {
    const uint32_t now = millis();
    if (now - start >= timeoutMs) return false;
    ImuSample s;
    if (imu_.read(s) && imuQuiet(s, now) && s.az > ON_DESK_MIN_AZ) {
      if (restAt == 0) restAt = nz(now);
      if (now - restAt >= BOOT_REST_MS) return true;
    } else {
      restAt = 0;
    }
    delay(10);
  }
}

// ------------------------------------------------------------------ settings changed by the panel

void SensorHub::applySettings() {
  if (cfg_ == nullptr) return;
  const uint16_t pct = cfg_->touchThresholdPct;
  if (pct != touchPctSeen_) {
    touchPctSeen_ = pct;
    touch_.setThresholdPct(pct);
    log_i("sensors: touch threshold now %u%%", (unsigned)touch_.thresholdPct());
  }
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    const uint16_t t = cfg_->cliffThreshold[i];
    if (t == cliffCfgSeen_[i]) continue;
    cliffCfgSeen_[i] = t;
    cliff_.setThreshold(i, t);          // 0 = back to automatic, calibrated at the next rest
    cliffCalAt_ = 0;
    log_i("sensors: cliff threshold %u now %u%s", (unsigned)i, (unsigned)t, t ? "" : " (automatic)");
  }
}

// ------------------------------------------------------------------ automatic cliff calibration

// Runs in the sensor task while the robot rests on the desk: makes up for a boot calibration
// that was postponed or rejected, and repairs automatic thresholds that turned out wrong for
// the surface the robot stands on now. Fixed (user) thresholds are never touched.
bool SensorHub::autoCalibrateCliff(uint32_t now) {
  if (!cliff_.anyAutomatic()) return false;
  if (cliff_.allCalibrated() && !cliffRecalWanted_) return false;
  if (motorsBusy_ || restSince_ == 0 || now - restSince_ < CLIFF_CAL_REST_MS) return false;
  if (cliffCalAt_ != 0) {
    if (cliffCalRest_ != restSince_) cliffCalRetryMs_ = CLIFF_CAL_RETRY_MS;   // moved since: a new spot
    if (now - cliffCalAt_ < cliffCalRetryMs_) return false;
  }
  cliffCalAt_   = nz(now);
  cliffCalRest_ = restSince_;
  cliffRecalWanted_ = false;
  log_i("sensors: automatic cliff calibration");
  if (cliff_.calibrateAuto()) {
    cliffCalRetryMs_ = CLIFF_CAL_RETRY_MS;
  } else {
    if (cliffCalRetryMs_ < CLIFF_CAL_RETRY_MAX_MS) cliffCalRetryMs_ *= 2;
    log_w("sensors: cliff calibration rejected — wheels stay blocked; put the robot on the desk "
          "(next try in %u s)", (unsigned)(cliffCalRetryMs_ / 1000));
  }
  return true;
}

// ------------------------------------------------------------------ requests from other tasks

bool SensorHub::serviceRequests() {
  bool blocked = false;
  if (motorsBusy_ && (cliffCalReq_ || touchCalReq_)) {
    // The wheels started between the request and now: refuse, the caller reports it.
    log_w("sensors: calibration refused, the wheels are turning");
    calRefused_ = true;
    cliffCalReq_ = false;
    touchCalReq_ = false;
    return false;
  }
  if (cliffCalReq_) {
    log_i("sensors: cliff calibration requested");
    if (!cliff_.calibrateOnTable()) log_w("sensors: cliff calibration rejected for at least one sensor");
    storeCliffThresholds();
    cliffCalReq_ = false;
    blocked = true;
  }
  if (touchCalReq_) {
    log_i("sensors: touch calibration requested");
    touch_.recalibrate();
    touchCalReq_ = false;
    blocked = true;
  }
  return blocked;
}

void SensorHub::storeCliffThresholds() {
  if (cfg_ == nullptr) return;
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    // A rejected sensor has threshold 0, which in the settings means "automatic".
    const uint16_t t = cliff_.calibrated(i) ? cliff_.threshold(i) : 0;
    cliffCfgSeen_[i]        = t;        // already in effect: applySettings() has nothing to do
    cfg_->cliffThreshold[i] = t;
  }
  restFault_ = false;
  voidRestSince_ = 0;
}

bool SensorHub::calibrateCliff() {
  if (motorsBusy_) {
    log_w("sensors: cliff calibration refused, the wheels are turning");
    return false;
  }
  // The ADC belongs to the sensor task; hand the job over and wait unless we are that task
  // (or it is not running yet).
  if (taskHandle_ == nullptr || xTaskGetCurrentTaskHandle() == taskHandle_) {
    if (!cliff_.calibrateOnTable()) log_w("sensors: cliff calibration rejected for at least one sensor");
    storeCliffThresholds();
    return true;
  }
  calRefused_ = false;
  cliffCalReq_ = true;
  for (uint32_t waited = 0; cliffCalReq_ && waited < CAL_WAIT_MS; waited += CAL_POLL_MS) {
    vTaskDelay(pdMS_TO_TICKS(CAL_POLL_MS));
  }
  if (cliffCalReq_) {
    cliffCalReq_ = false;               // do not let it run later, behind the caller's back
    log_w("sensors: cliff calibration did not complete in time");
    return false;
  }
  return !calRefused_;
}

bool SensorHub::recalibrateTouch() {
  if (motorsBusy_) {
    log_w("sensors: touch calibration refused, the wheels are turning");
    return false;
  }
  if (taskHandle_ == nullptr || xTaskGetCurrentTaskHandle() == taskHandle_) {
    touch_.recalibrate();
    return true;
  }
  calRefused_ = false;
  touchCalReq_ = true;
  for (uint32_t waited = 0; touchCalReq_ && waited < CAL_WAIT_MS; waited += CAL_POLL_MS) {
    vTaskDelay(pdMS_TO_TICKS(CAL_POLL_MS));
  }
  if (touchCalReq_) {
    touchCalReq_ = false;
    log_w("sensors: touch calibration did not complete in time");
    return false;
  }
  return !calRefused_;
}

void SensorHub::resetHeading() { headingResetReq_ = true; }

// ------------------------------------------------------------------ fusion (sensor task)

void SensorHub::fuse(uint32_t now, float dtS) {
  const bool motors      = motorsBusy_;
  const bool wasFreeFall = snap_.freeFall;

  if (headingResetReq_) {
    headingResetReq_ = false;
    snap_.heading = 0;
    log_i("sensors: heading reset — the owner is straight ahead");
  }

  // ---- IMU: orientation, stillness, free fall, shake, flip, bump
  ImuSample s;
  if (imu_.ok() && imu_.read(s)) {
    snap_.ax = s.ax; snap_.ay = s.ay; snap_.az = s.az;
    snap_.gx = s.gx; snap_.gy = s.gy; snap_.gz = s.gz;

    const float gmag = sqrtf(s.ax * s.ax + s.ay * s.ay + s.az * s.az);

    snap_.pitch = atan2f(s.ax, sqrtf(s.ay * s.ay + s.az * s.az)) * RAD_TO_DEG_F;
    snap_.roll  = atan2f(s.ay, s.az) * RAD_TO_DEG_F;

    // Stillness must not depend on the bias estimate: a bias calibrated while the robot was
    // being carried would otherwise keep "still" false forever and never get repaired.
    const bool quiet = imuQuiet(s, now);
    const bool still = quiet && !motors;
    if (still) {
      if (stillSince_ == 0) stillSince_ = nz(now);
      lastStillAt_ = nz(now);
    } else {
      stillSince_ = 0;
    }
    snap_.still = still;
    if (still && s.az > ON_DESK_MIN_AZ) {
      if (restSince_ == 0) restSince_ = nz(now);
    } else {
      restSince_ = 0;
    }
    const bool settled = still && now - stillSince_ >= STILL_SETTLE_MS;
    if (settled) {
      imu_.trackBias(s.gx, s.gy, s.gz, dtS);     // whatever is left while resting is bias
    } else {
      // gz is right-handed about z-up (counter-clockwise positive); heading counts right turns positive.
      snap_.heading = wrapDeg(snap_.heading - s.gz * dtS);
    }

    // free fall: |g| collapses for IMU_FREEFALL_MS
    if (gmag < IMU_FREEFALL_G) {
      if (lowGSince_ == 0) lowGSince_ = nz(now);
      snap_.freeFall = now - lowGSince_ >= IMU_FREEFALL_MS;
    } else {
      lowGSince_ = 0;
      snap_.freeFall = false;
    }
    if (wasFreeFall && !snap_.freeFall) {
      landedAt_ = nz(now);
      impactG_  = gmag;
    }
    const bool afterLanding = landedAt_ != 0 && now - landedAt_ < LANDING_QUIET_MS;

    // shake: leaky integral of |g| deviation; our own driving, falls and landings do not count
    shakeEnergy_ *= IMU_SHAKE_DECAY;
    if (snap_.freeFall) {
      shakeEnergy_ = 0;
    } else if (!motors && !afterLanding) {
      shakeEnergy_ += fabsf(gmag - 1.0f);
    }
    if (!snap_.shaking && shakeEnergy_ > IMU_SHAKE_ENERGY) snap_.shaking = true;
    else if (snap_.shaking && shakeEnergy_ < IMU_SHAKE_ENERGY * 0.5f) snap_.shaking = false;

    // flipped, with hysteresis on az
    if (!snap_.flipped && s.az < IMU_FLIP_ENTER_Z) snap_.flipped = true;
    else if (snap_.flipped && s.az > IMU_FLIP_EXIT_Z) snap_.flipped = false;

    // bump: a hit on a resting robot (someone knocked it), or a rough put-down right after a lift
    const bool recentlyStill  = lastStillAt_ != 0 && now - lastStillAt_ <= STILL_RECENT_MS;
    const bool recentlyLifted = lastLiftedAt_ != 0 && now - lastLiftedAt_ <= PUTDOWN_BUMP_MS;
    if (gmag > IMU_BUMP_G && (recentlyStill || recentlyLifted) && !motors && !snap_.freeFall && !afterLanding &&
        (lastBumpAt_ == 0 || now - lastBumpAt_ >= BUMP_RATE_MS)) {
      lastBumpAt_  = nz(now);
      bumpPending_ = true;
      bumpG_       = gmag;
    }
  } else if (!imu_.ok()) {
    snap_.still    = !motors;
    snap_.freeFall = snap_.flipped = snap_.shaking = false;
    stillSince_    = 0;
    lowGSince_     = 0;
    shakeEnergy_   = 0;
    // No IMU to tell a hand from the desk: "not driving" has to do for the cliff calibration.
    if (motors) restSince_ = 0;
    else if (restSince_ == 0) restSince_ = nz(now);
  }
  // (a single failed burst read keeps the previous IMU values)

#if HAS_CLIFF
  // ---- cliff sensors and "lifted"
  cliff_.update(now);
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    snap_.cliff[i]    = cliff_.cliff(i);
    snap_.cliffRaw[i] = cliff_.raw(i);
  }
  // Plausibility: a robot that rests the right way up on something is not in the air, whatever
  // the three sensors say (black mouse pad, thresholds from another desk). That is a sensor
  // fault: the cliff flags keep the wheels blocked, but nobody is told "lifted".
  const bool allVoid = cliff_.all();
  if (imu_.ok()) {
    if (allVoid && restSince_ != 0) {
      if (voidRestSince_ == 0) voidRestSince_ = nz(now);
      if (!restFault_ && now - voidRestSince_ >= CLIFF_FAULT_REST_MS) {
        restFault_ = true;
        movingSince_ = 0;
        cliffRecalWanted_ = true;       // automatic thresholds get one more chance on this surface
        log_w("sensors: all cliff sensors see void but the robot rests on something — not lifted; "
              "thresholds are wrong for this surface (raw %u %u %u), calibrate the edge sensors",
              (unsigned)cliff_.raw(0), (unsigned)cliff_.raw(1), (unsigned)cliff_.raw(2));
      }
    } else {
      voidRestSince_ = 0;
    }
    if (restFault_) {
      if (!allVoid) {
        restFault_ = false;
      } else if (!snap_.still && !motors) {
        if (movingSince_ == 0) movingSince_ = nz(now);
        if (now - movingSince_ >= CLIFF_FAULT_MOVE_MS) restFault_ = false;   // picked up for real
      } else {
        movingSince_ = 0;
      }
    }
  } else {
    restFault_ = false;
    voidRestSince_ = 0;
  }
  // An uncalibrated sensor reports an edge to be safe; that alone is no evidence of a lift.
  if (allVoid && cliff_.allCalibrated() && !restFault_ && !snap_.freeFall && !snap_.flipped) {
    if (liftedSince_ == 0) liftedSince_ = nz(now);
    snap_.lifted = now - liftedSince_ >= LIFT_CONFIRM_MS;
    if (snap_.lifted) lastLiftedAt_ = nz(now);
  } else {
    liftedSince_ = 0;
    snap_.lifted = false;
  }
#else
  // ---- "lifted" without edge sensors (Lite build): the IMU alone. A lift begins with a jolt
  // of |g| on a robot that was still a moment ago, and is confirmed when the robot keeps moving
  // for IMU_LIFT_CONFIRM_MS or tilts past IMU_LIFT_TILT_DEG: a hand is never level and never
  // steady. A jolt after which the robot is still again within IMU_LIFT_CANCEL_MS was a knock on
  // the desk. Put down = resting upright for IMU_LIFT_PUTDOWN_MS. Known limit: a robot carried
  // perfectly level and perfectly smoothly reads as standing on the desk; held still in the
  // air it reads as put down after 0.8 s (the Full robot's edge sensors would keep saying
  // "lifted"). The cliff fields of the snapshot stay false.
  cliff_.update(now);
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    snap_.cliff[i]    = false;
    snap_.cliffRaw[i] = 0;
  }
  if (!imu_.ok() || snap_.freeFall || snap_.flipped) {
    liftJoltAt_ = 0;
    snap_.lifted = false;
  } else {
    const float g = sqrtf(snap_.ax * snap_.ax + snap_.ay * snap_.ay + snap_.az * snap_.az);
    const bool jolt   = fabsf(g - 1.0f) > IMU_LIFT_G;
    const bool tilted = fabsf(snap_.pitch) > IMU_LIFT_TILT_DEG || fabsf(snap_.roll) > IMU_LIFT_TILT_DEG;
    if (!snap_.lifted) {
      if (liftJoltAt_ == 0) {
        const bool wasStill = lastStillAt_ != 0 && now - lastStillAt_ <= STILL_RECENT_MS * 5;
        if (jolt && wasStill && !motors) liftJoltAt_ = nz(now);
      } else if (snap_.still) {
        if (stillSince_ != 0 && now - stillSince_ >= IMU_LIFT_CANCEL_MS) liftJoltAt_ = 0;   // a knock
      } else if (now - liftJoltAt_ >= IMU_LIFT_CONFIRM_MS || tilted) {
        snap_.lifted = true;
        lastLiftedAt_ = nz(now);
      }
    } else {
      lastLiftedAt_ = nz(now);
      if (restSince_ != 0 && now - restSince_ >= IMU_LIFT_PUTDOWN_MS) {
        snap_.lifted = false;
        liftJoltAt_ = 0;
      }
    }
  }
  liftedSince_ = 0;
#endif  // HAS_CLIFF

  // ---- touch pads
  touch_.update(now);
  for (uint8_t i = 0; i < TOUCH_COUNT; i++) {
    snap_.touch[i]      = touch_.pressed(i);
    snap_.touchSince[i] = touch_.since(i);
    snap_.touchRaw[i]   = touch_.raw(i);
  }

  // ---- microphone. It shares a small shell with a buzzer, a speaker, two gear motors and six
  // servos: while the robot makes noise itself (and a moment after) the mic is muted, so its
  // own sounds are never taken for the owner clapping, shouting or talking.
  bool noisy = motors;
  for (uint8_t i = 0; i < (uint8_t)NoiseSource::_Count; i++) noisy = noisy || noise_[i];
  if (noisy) lastNoiseAt_ = nz(now);
  if (noisy || (lastNoiseAt_ != 0 && now - lastNoiseAt_ < MIC_SELF_NOISE_HOLD_MS)) mic_.mute(now);
  else mic_.update(now);
  snap_.micEnvelope = mic_.envelope();
  snap_.micPeak     = mic_.peak();
  snap_.talking     = mic_.talking();

  // ---- battery (0 V published when nothing is connected to the divider)
  batt_.update(now, motors);
  snap_.vbat     = batt_.present() ? batt_.volts() : 0.0f;
  snap_.battPct  = batt_.percent();
  snap_.charging = batt_.charging();

  // ---- ToF
  tof_.update();
  snap_.tofMm       = tof_.ok() ? tof_.mm() : (uint16_t)TOF_NONE_MM;
  snap_.objectAhead = snap_.tofMm < TOF_OBJECT_MM;

  // ---- radar: presence outlives a short loss of target (OWNER_LEFT_MS)
  radar_.update(now);
  snap_.radarOk = radar_.ok();
  if (motors) lastMotorsAt_ = nz(now);
  if (snap_.radarOk) {
    // The LD2410C is meant for a fixed mount: while the robot drives or turns, every wall has
    // relative velocity and shows up as a moving target. Freeze the verdict from before the
    // move: a present owner stays present, an absent one stays absent.
    const bool selfMotion = motors || (lastMotorsAt_ != 0 && now - lastMotorsAt_ < RADAR_SELF_MOTION_HOLD_MS);
    if (selfMotion) {
      if (snap_.ownerPresent) ownerLastSeen_ = nz(now);
    } else if (radar_.present()) {
      ownerLastSeen_ = nz(now);
      lastOwnerDist_ = radar_.distCm();
    }
    snap_.ownerPresent = ownerLastSeen_ != 0 && now - ownerLastSeen_ < OWNER_LEFT_MS;
    snap_.ownerMoving  = !selfMotion && radar_.present() && radar_.moving();
    snap_.ownerDistCm  = snap_.ownerPresent ? lastOwnerDist_ : 0;
    snap_.ownerEnergy  = radar_.energy();
  } else {
    ownerLastSeen_     = 0;
    snap_.ownerPresent = snap_.ownerMoving = false;
    snap_.ownerDistCm  = 0;
    snap_.ownerEnergy  = 0;
  }

  // ---- fake power button (BOOT, active low), debounced
  const bool raw = digitalRead(PIN_FAKE_BUTTON) == LOW;
  if (raw != btnRaw_) {
    btnRaw_   = raw;
    btnRawAt_ = now;
  }
  if (snap_.fakeButton != btnRaw_ && now - btnRawAt_ >= BUTTON_DEBOUNCE_MS) snap_.fakeButton = btnRaw_;

  snap_.motorsBusy = motors;
  snap_.t = now;
}

// ------------------------------------------------------------------ edges → events (sensor task)

void SensorHub::detectEvents(uint32_t now) {
  // ---- touch pads: press (arg = pad), release (arg = hold ms), long head hold once per hold
  for (uint8_t i = 0; i < TOUCH_COUNT; i++) {
    const bool t = snap_.touch[i];
    if (t == prevTouch_[i]) continue;
    prevTouch_[i] = t;
    if (t) {
      touchPressAt_[i] = snap_.touchSince[i] ? snap_.touchSince[i] : now;
      events.post(TOUCH_PRESS[i], i);
    } else {
      events.post(TOUCH_RELEASE[i], (int32_t)(now - touchPressAt_[i]));
      if (i == 0) touchLongSent_ = false;
    }
  }
  if (snap_.touch[0] && !touchLongSent_ && now - touchPressAt_[0] >= TOUCH_LONG_MS) {
    touchLongSent_ = true;
    events.post(Ev::TouchHeadLong, (int32_t)(now - touchPressAt_[0]));
  }

  // ---- handling
  if (snap_.shaking && !prevShaking_) events.post(Ev::Shake, (int32_t)(shakeEnergy_ * 10.0f));
  prevShaking_ = snap_.shaking;

  if (snap_.freeFall && !prevFreeFall_) events.post(Ev::FreeFall, 0);
  if (!snap_.freeFall && prevFreeFall_) events.post(Ev::Landed, (int32_t)(impactG_ * 100.0f));
  prevFreeFall_ = snap_.freeFall;

  if (snap_.flipped != prevFlipped_) {
    prevFlipped_ = snap_.flipped;
    events.post(snap_.flipped ? Ev::Flipped : Ev::Upright, (int32_t)(snap_.az * 100.0f));
  }

  if (snap_.lifted != prevLifted_) {
    prevLifted_ = snap_.lifted;
    if (snap_.lifted) {
      liftedAt_ = now;
      events.post(Ev::Lifted, 0);
    } else if (!snap_.freeFall) {          // dropped instead of put down → FreeFall says it
      events.post(Ev::PutDown, (int32_t)(now - liftedAt_));
    }
  }

  if (bumpPending_) {
    bumpPending_ = false;
    events.post(Ev::Bumped, (int32_t)(bumpG_ * 100.0f));
  }

  // ---- cliff: arg = mask bit0 FL, bit1 FR for the front; raw reading for the rear
  const bool front = snap_.cliff[0] || snap_.cliff[1];
  const bool rear  = snap_.cliff[2];
  if (front && !prevCliffFront_) events.post(Ev::CliffFront, (snap_.cliff[0] ? 1 : 0) | (snap_.cliff[1] ? 2 : 0));
  if (rear && !prevCliffRear_) events.post(Ev::CliffRear, snap_.cliffRaw[2]);
  if (!front && !rear && (prevCliffFront_ || prevCliffRear_)) events.post(Ev::CliffClear, 0);
  prevCliffFront_ = front;
  prevCliffRear_  = rear;

  // ---- sound (arg = envelope / clap peak)
  if (mic_.takeClap()) events.post(Ev::Clap, mic_.peak());
  const bool loud = mic_.loud();
  if (loud && !prevLoud_) events.post(Ev::Loud, mic_.envelope());
  prevLoud_ = loud;
  const bool talk = mic_.talking();
  if (talk && !prevTalk_) events.post(Ev::Talking, mic_.envelope());
  prevTalk_ = talk;
  const bool silent = mic_.silent();
  if (silent && !prevSilent_) events.post(Ev::Silence, mic_.envelope());
  prevSilent_ = silent;

  // ---- owner (radar, arg = cm)
  const bool present = snap_.ownerPresent;
  const uint16_t dist = snap_.ownerDistCm;
  if (present != prevOwner_) {
    prevOwner_ = present;
    if (present) {
      events.post(Ev::OwnerArrived, dist);
    } else {
      if (prevNear_) {
        prevNear_ = false;
        events.post(Ev::OwnerFar, 0);
      }
      events.post(Ev::OwnerLeft, 0);
    }
  }
  if (present && dist > 0) {
    if (!prevNear_ && dist < OWNER_NEAR_CM) {
      prevNear_ = true;
      events.post(Ev::OwnerNear, dist);
    } else if (prevNear_ && dist > OWNER_FAR_CM) {
      prevNear_ = false;
      events.post(Ev::OwnerFar, dist);
    }
  }

  // ---- owner leaning in (ToF, arg = mm), only while we are not driving into things ourselves
  const bool close = tof_.ok() && snap_.tofMm < TOF_LEAN_IN_MM && !snap_.motorsBusy;
  if (!prevLean_) {
    if (close) {
      if (leanSince_ == 0) leanSince_ = nz(now);
      if (now - leanSince_ >= LEAN_CONFIRM_MS) {
        prevLean_    = true;
        unleanSince_ = 0;
        events.post(Ev::OwnerLeaningIn, snap_.tofMm);
      }
    } else {
      leanSince_ = 0;
    }
  } else {
    const bool away = !tof_.ok() || snap_.tofMm > LEAN_RELEASE_MM || snap_.motorsBusy;
    if (away) {
      if (unleanSince_ == 0) unleanSince_ = nz(now);
      if (now - unleanSince_ >= LEAN_RELEASE_MS) {
        prevLean_  = false;
        leanSince_ = 0;
        events.post(Ev::OwnerLeanedBack, snap_.tofMm);
      }
    } else {
      unleanSince_ = 0;
    }
  }

  // ---- object in front of the paw (ToF, arg = mm)
  if (snap_.objectAhead != prevObject_) {
    prevObject_ = snap_.objectAhead;
    events.post(snap_.objectAhead ? Ev::ObjectAhead : Ev::ObjectGone, snap_.tofMm);
  }

  // ---- fake power button: FakeButton on press, FakeButtonLong once per long hold
  const bool b = snap_.fakeButton;
  if (b && !prevFakeButton_) {
    buttonDownAt_   = now;
    buttonLongSent_ = false;
    events.post(Ev::FakeButton, 0);
  }
  if (b && !buttonLongSent_ && now - buttonDownAt_ >= BUTTON_LONG_MS) {
    buttonLongSent_ = true;
    events.post(Ev::FakeButtonLong, (int32_t)(now - buttonDownAt_));
  }
  prevFakeButton_ = b;

  // ---- power (arg = percent / millivolts)
  const bool low = batt_.low();
  if (low && !prevLow_) events.post(Ev::BatteryLow, batt_.percent());
  prevLow_ = low;
  const bool crit = batt_.critical();
  if (crit && !prevCrit_) events.post(Ev::BatteryCritical, batt_.percent());
  prevCrit_ = crit;
  const bool chg = batt_.charging();
  if (chg != prevCharging_) {
    prevCharging_ = chg;
    events.post(chg ? Ev::ChargerConnected : Ev::ChargerRemoved, (int32_t)(batt_.volts() * 1000.0f));
  }
}

}  // namespace troll
