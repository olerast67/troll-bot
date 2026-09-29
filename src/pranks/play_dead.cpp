// Troll Bot — play_dead: screen off, servos limp, nothing for up to eight minutes. The moment
// a face leans in over the ToF (or a finger pokes it): white flash, scream, bite, evil laugh.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kMaxMs      = 8u * 60u * 1000u;
constexpr uint32_t kFilmMaxMs  = 30000;
constexpr uint32_t kSettleMs   = 2000;   // no triggers right after "dying"
constexpr uint32_t kBiteMs     = 900;
constexpr uint32_t kLaughMs    = 2500;
constexpr uint32_t kWakeMs     = 600;
constexpr uint16_t kFarMm      = TOF_LEAN_IN_MM + 50;   // the view must clear before a lean-in counts
}  // namespace

float PlayDeadPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  if (!pu::ownerWithinFar(c)) return 0;     // nobody close enough to lean in
  return pu::clampScore(0.9f * pu::grudgeBoost(c.mood, 0.9f));
}

void PlayDeadPrank::start(Ctx& c) {
  tofArmed_ = c.s.tofMm >= kFarMm;
  touchWas_ = pu::anyTouch(c.s);
  c.r.face.setIdle(false);
  c.r.face.setScreen(false);
  c.r.audio.stop();
  c.r.motion.cancelManeuver();
  c.r.motion.stop();
  c.r.motion.relax();
  end_.set(c.now, pu::span(c, kMaxMs, kFilmMaxMs));
  settle_.set(c.now, kSettleMs);
  step_ = Step::Dead;
}

bool PlayDeadPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Dead: {
      const bool touch     = pu::anyTouch(c.s);
      const bool touchEdge = touch && !touchWas_;
      touchWas_ = touch;
      if (c.s.tofMm >= kFarMm) tofArmed_ = true;
      const bool leanIn = tofArmed_ && c.s.tofMm < TOF_LEAN_IN_MM;
      if (settle_.due(c.now) && (leanIn || touchEdge)) {
        c.r.face.setScreen(true);
        c.r.face.flash(150);
        c.r.face.setExpression(Expression::Evil, 0);
        c.r.face.lookAt(pu::ownerSide(c), -0.3f, 0);
        c.r.audio.play(Sound::Scream, true);
        c.r.motion.gesture(Gesture::Bite);
        t_.set(c.now, kBiteMs);
        step_ = Step::Scare;
      } else if (end_.due(c.now)) {
        // Nobody came. Quietly come back to life as if nothing happened.
        c.r.face.setScreen(true);
        c.r.face.setExpression(Expression::Neutral, 600);
        c.r.face.setIdle(true);
        c.r.motion.gesture(Gesture::Wake);
        t_.set(c.now, kWakeMs);
        step_ = Step::Finish;
      }
      break;
    }
    case Step::Scare:
      if (t_.due(c.now)) {
        c.r.audio.play(Sound::EvilLaugh);
        c.r.motion.gesture(Gesture::TailWag);
        t_.set(c.now, pu::beat(c, kLaughMs));
        step_ = Step::Laugh;
      }
      break;
    case Step::Laugh:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 500);
        c.r.face.lookAt(0, 0, 300);
        c.r.face.setIdle(true);
        t_.set(c.now, pu::beat(c, kWakeMs));
        step_ = Step::Finish;
      }
      break;
    case Step::Finish:
      if (t_.due(c.now)) {
        step_ = Step::Done;
        return false;
      }
      break;
    case Step::Done:
      return false;
  }
  return true;
}

void PlayDeadPrank::abort(Ctx& c) {
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

}  // namespace troll
