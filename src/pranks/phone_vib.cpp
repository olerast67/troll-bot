// Troll Bot — phone_vib: the wheels buzz against the desk like a phone on vibrate, two or
// three short bursts, while the face is the picture of innocence.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kBurstMinMs = 300;
constexpr uint32_t kBurstMaxMs = 600;
constexpr uint32_t kGapMinMs   = 400;
constexpr uint32_t kGapMaxMs   = 900;
constexpr uint32_t kHoldMs     = 1200;
}  // namespace

float PhoneVibPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.7f * pu::boredomBoost(c.mood, 0.5f) * pu::fatiguePenalty(c.mood, 0.5f));
}

void PhoneVibPrank::startBurst(Ctx& c) {
  const uint32_t ms = pu::rangeMs(c, kBurstMinMs, kBurstMaxMs);
  // Wiggle param = duration in ms; we cancel it ourselves when the timer runs out anyway.
  if (!c.r.motion.startManeuver(Maneuver::Wiggle, (float)ms)) {
    t_.set(c.now, pu::beat(c, kHoldMs));
    step_ = Step::Hold;
    return;
  }
  t_.set(c.now, ms);
  step_ = Step::Burst;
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
      if (t_.due(c.now)) {
        c.r.motion.cancelManeuver();
        c.r.motion.stop();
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
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  step_ = Step::Done;
}

}  // namespace troll
