// Troll Bot — phone_vib: a phone on vibrate, somewhere on the desk, two or three short
// bursts, while the face is the picture of innocence. Full: the wheels buzz against the desk
// (Wiggle). Lite: the head and the ears shiver in 40 ms steps over a low buzzer hum, which
// through the shell sounds much the same.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kBurstMinMs = 300;
constexpr uint32_t kBurstMaxMs = 600;
constexpr uint32_t kGapMinMs   = 400;
constexpr uint32_t kGapMaxMs   = 900;
constexpr uint32_t kHoldMs     = 1200;
#if !HAS_WHEELS
constexpr float    kJitterHead = 0.06f;
constexpr float    kJitterEar  = 0.12f;
constexpr float    kEarsRest   = 0.7f;
#endif
}  // namespace

float PhoneVibPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.7f * pu::boredomBoost(c.mood, 0.5f) * pu::fatiguePenalty(c.mood, 0.5f));
}

void PhoneVibPrank::startBurst(Ctx& c) {
  const uint32_t ms = pu::rangeMs(c, kBurstMinMs, kBurstMaxMs);
#if HAS_WHEELS
  // Wiggle param = duration in ms; we cancel it ourselves when the timer runs out anyway.
  if (!c.r.motion.startManeuver(Maneuver::Wiggle, (float)ms)) {
    t_.set(c.now, pu::beat(c, kHoldMs));
    step_ = Step::Hold;
    return;
  }
#else
  c.r.audio.tone(PHONE_VIB_BUZZ_HZ, (uint16_t)ms);
  flip_ = false;
  jit_.set(c.now, 0);
#endif
  t_.set(c.now, ms);
  step_ = Step::Burst;
}

// Lite only: one step of the shiver. Head and ears flip between two poses close together.
void PhoneVibPrank::jitter(Ctx& c) {
#if HAS_WHEELS
  (void)c;
#else
  if (!jit_.due(c.now)) return;
  jit_.set(c.now, PHONE_VIB_JITTER_MS);
  flip_ = !flip_;
  const float s = flip_ ? 1.f : -1.f;
  c.r.motion.head(s * kJitterHead, PHONE_VIB_JITTER_MS);
  c.r.motion.ears(kEarsRest + s * kJitterEar, kEarsRest - s * kJitterEar, PHONE_VIB_JITTER_MS);
#endif
}

void PhoneVibPrank::start(Ctx& c) {
  burst_  = 0;
  bursts_ = (uint8_t)c.rng.range(2, 3);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Innocent, 200);
  c.r.face.lookAt(0.6f, -0.5f, 300);     // looking anywhere but at you
  startBurst(c);
}

bool PhoneVibPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Burst:
      jitter(c);
      if (t_.due(c.now)) {
        c.r.motion.cancelManeuver();
        c.r.motion.stop();
#if !HAS_WHEELS
        c.r.motion.head(0.f, 120);
        c.r.motion.ears(kEarsRest, kEarsRest, 120);
#endif
        ++burst_;
        if (burst_ >= bursts_) {
          t_.set(c.now, pu::beat(c, kHoldMs));
          step_ = Step::Hold;
        } else {
          t_.set(c.now, pu::beat(c, pu::rangeMs(c, kGapMinMs, kGapMaxMs)));
          step_ = Step::Gap;
        }
      }
      break;
    case Step::Gap:
      if (t_.due(c.now)) startBurst(c);
      break;
    case Step::Hold:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 400);
        c.r.face.lookAt(0, 0, 300);
        step_ = Step::Done;
        return false;
      }
      break;
    case Step::Done:
      return false;
  }
  return true;
}

void PhoneVibPrank::abort(Ctx& c) {
  c.r.motion.cancelManeuver();
  c.r.motion.stop();
#if !HAS_WHEELS
  c.r.audio.stop();
  c.r.motion.head(0.f, 250);
  c.r.motion.ears(kEarsRest, kEarsRest, 250);
#endif
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  step_ = Step::Done;
}

}  // namespace troll
