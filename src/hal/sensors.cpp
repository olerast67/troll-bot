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
constexpr float    STILL_ACCEL_TOL_G   = 0.08f;   // | |g| - 1 | below this counts as resting
constexpr uint32_t STILL_SETTLE_MS     = 500;     // still this long before the bias tracker runs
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
inline float max3(float a, float b, float c) { return a > b ? (a > c ? a : c) : (b > c ? b : c); }

const Ev TOUCH_PRESS[TOUCH_COUNT]   = {Ev::TouchHead, Ev::TouchBack, Ev::TouchNose};
const Ev TOUCH_RELEASE[TOUCH_COUNT] = {Ev::TouchHeadRelease, Ev::TouchBackRelease, Ev::TouchNoseRelease};
}  // namespace

// ------------------------------------------------------------------ setup

bool SensorHub::begin(Settings& cfg) {
  cfg_ = &cfg;
  pinMode(PIN_FAKE_BUTTON, INPUT_PULLUP);

  const bool imuOk = imu_.begin();
  touch_.begin(cfg.touchThresholdPct);
  cliff_.begin(cfg.cliffThreshold);
  storeCliffThresholds();
  mic_.begin();
  batt_.begin();
  const bool tofOk = tof_.begin();
  radar_.begin();

  if (imuOk) {
    log_i("sensors: calibrating gyro (%u samples), keep the robot still", (unsigned)IMU_GYRO_CAL_SAMPLES);
    imu_.calibrateGyro(IMU_GYRO_CAL_SAMPLES);
  }
  log_i("sensors: imu %s | tof %s | radar decided after %u ms | touch, cliff, mic, battery ok (%.2f V, %u%%)",
        imuOk ? "ok" : "MISSING", tofOk ? "ok" : "MISSING", (unsigned)RADAR_TIMEOUT_MS, batt_.volts(),
        batt_.percent());

  snap_ = SensorSnapshot{};
  snap_.vbat     = batt_.volts();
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
    if (serviceRequests()) {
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

// ------------------------------------------------------------------ requests from other tasks

bool SensorHub::serviceRequests() {
  bool blocked = false;
  if (cliffCalReq_) {
    log_i("sensors: cliff calibration requested");
    cliff_.calibrateOnTable();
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
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) cfg_->cliffThreshold[i] = cliff_.threshold(i);
}

void SensorHub::calibrateCliff() {
  // The ADC belongs to the sensor task; hand the job over and wait unless we are that task
  // (or it is not running yet).
  if (taskHandle_ == nullptr || xTaskGetCurrentTaskHandle() == taskHandle_) {
    cliff_.calibrateOnTable();
    storeCliffThresholds();
    return;
  }
  cliffCalReq_ = true;
  for (uint32_t waited = 0; cliffCalReq_ && waited < CAL_WAIT_MS; waited += CAL_POLL_MS) {
    vTaskDelay(pdMS_TO_TICKS(CAL_POLL_MS));
  }
  if (cliffCalReq_) log_w("sensors: cliff calibration did not complete in time");
}

void SensorHub::recalibrateTouch() {
  if (taskHandle_ == nullptr || xTaskGetCurrentTaskHandle() == taskHandle_) {
    touch_.recalibrate();
    return;
  }
  touchCalReq_ = true;
  for (uint32_t waited = 0; touchCalReq_ && waited < CAL_WAIT_MS; waited += CAL_POLL_MS) {
    vTaskDelay(pdMS_TO_TICKS(CAL_POLL_MS));
  }
  if (touchCalReq_) log_w("sensors: touch calibration did not complete in time");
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
    const float rate = max3(fabsf(s.gx), fabsf(s.gy), fabsf(s.gz));

    snap_.pitch = atan2f(s.ax, sqrtf(s.ay * s.ay + s.az * s.az)) * RAD_TO_DEG_F;
    snap_.roll  = atan2f(s.ay, s.az) * RAD_TO_DEG_F;

    const bool quiet = fabsf(gmag - 1.0f) < STILL_ACCEL_TOL_G && rate < IMU_STILL_GYRO_DPS;
    const bool still = quiet && !motors;
    if (still) {
      if (stillSince_ == 0) stillSince_ = nz(now);
      lastStillAt_ = nz(now);
    } else {
      stillSince_ = 0;
    }
    snap_.still = still;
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
  }
  // (a single failed burst read keeps the previous IMU values)

  // ---- cliff sensors and "lifted"
  cliff_.update(now);
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    snap_.cliff[i]    = cliff_.cliff(i);
    snap_.cliffRaw[i] = cliff_.raw(i);
  }
  if (cliff_.all() && !snap_.freeFall && !snap_.flipped) {
    if (liftedSince_ == 0) liftedSince_ = nz(now);
    snap_.lifted = now - liftedSince_ >= LIFT_CONFIRM_MS;
    if (snap_.lifted) lastLiftedAt_ = nz(now);
  } else {
    liftedSince_ = 0;
    snap_.lifted = false;
  }

  // ---- touch pads
  touch_.update(now);
  for (uint8_t i = 0; i < TOUCH_COUNT; i++) {
    snap_.touch[i]      = touch_.pressed(i);
    snap_.touchSince[i] = touch_.since(i);
    snap_.touchRaw[i]   = touch_.raw(i);
  }

  // ---- microphone
  mic_.update(now);
  snap_.micEnvelope = mic_.envelope();
  snap_.micPeak     = mic_.peak();
  snap_.talking     = mic_.talking();

  // ---- battery
  batt_.update(now);
  snap_.vbat     = batt_.volts();
  snap_.battPct  = batt_.percent();
  snap_.charging = batt_.charging();

  // ---- ToF
  tof_.update();
  snap_.tofMm       = tof_.ok() ? tof_.mm() : (uint16_t)TOF_NONE_MM;
  snap_.objectAhead = snap_.tofMm < TOF_OBJECT_MM;

  // ---- radar: presence outlives a short loss of target (OWNER_LEFT_MS)
  radar_.update(now);
  snap_.radarOk = radar_.ok();
  if (snap_.radarOk) {
    if (radar_.present()) {
      ownerLastSeen_ = nz(now);
      lastOwnerDist_ = radar_.distCm();
    }
    snap_.ownerPresent = ownerLastSeen_ != 0 && now - ownerLastSeen_ < OWNER_LEFT_MS;
    snap_.ownerMoving  = radar_.present() && radar_.moving();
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
