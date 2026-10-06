// Troll Bot — sneak: only while the owner is away. After two minutes of continued absence
// it wanders around the desk (cliff safety inside the maneuver), turns back to face the
// owner's chair and freezes with an innocent face. It has been here the whole time.
#include "pranks/pranks.h"

#if HAS_WHEELS   // the chassis pranks exist only on the Full robot

namespace troll {

namespace {
constexpr uint32_t kAbsentMs      = 2u * 60u * 1000u;
constexpr uint32_t kFilmAbsentMs  = 3000;
constexpr uint32_t kWanderMinS    = 15;
constexpr uint32_t kWanderMaxS    = 40;
constexpr uint32_t kFilmWanderS   = 5;
constexpr uint32_t kWanderSlackMs = 5000;
constexpr uint32_t kTurnMaxMs     = 8000;
}  // namespace

float SneakPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  if (c.ownerHere) return 0;               // the whole point: nobody watches it move
  return pu::clampScore(1.0f * pu::fatiguePenalty(c.mood, 0.6f));
}

void SneakPrank::start(Ctx& c) {
  absentAt_ = c.now;
  stepAt_   = c.now;
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Bored, 400);
  c.r.face.setIdle(true);
  step_ = Step::WaitAbsent;
}

void SneakPrank::freeze(Ctx& c) {
  c.r.motion.cancelManeuver();
  c.r.motion.stop();
  c.r.motion.gesture(Gesture::EarsUp);
  c.r.face.setExpression(Expression::Innocent, 200);
  c.r.face.lookAt(0, -0.2f, 200);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

bool SneakPrank::update(Ctx& c) {
  // In film mode the operator is in the room by definition; ignore presence so the
  // wander → turn → freeze choreography can be filmed.
  const bool watched = c.ownerHere && !c.filmMode;
  switch (step_) {
    case Step::WaitAbsent:
      if (watched) {
        // They came back before anything happened. Nothing to see here.
        c.r.face.setExpression(Expression::Neutral, 400);
        step_ = Step::Done;
        return false;
      }
      if (elapsed(c.now, absentAt_) >= pu::span(c, kAbsentMs, kFilmAbsentMs)) {
        const uint32_t secs = pu::span(c, pu::rangeMs(c, kWanderMinS, kWanderMaxS), kFilmWanderS);
        wanderMaxMs_ = secs * 1000u + kWanderSlackMs;
        stepAt_      = c.now;
        c.r.face.setExpression(Expression::Scheming, 300);
        step_ = Step::Wander;
        if (!c.r.motion.startManeuver(Maneuver::Wander, (float)secs)) freeze(c);
      }
      break;
    case Step::Wander:
      if (watched) {
        freeze(c);            // caught mid-move: stop dead, innocent face
        return false;
      }
      if (pu::pollManeuver(c, stepAt_, wanderMaxMs_) != pu::Poll::Wait) {
        c.r.motion.stop();
        stepAt_ = c.now;
        step_   = Step::Turn;
        if (!c.r.motion.startManeuver(Maneuver::TurnToHeading, c.ownerHeading)) {
          freeze(c);
          return false;
        }
      }
      break;
    case Step::Turn:
      if (watched || pu::pollManeuver(c, stepAt_, kTurnMaxMs) != pu::Poll::Wait) {
        freeze(c);
        return false;
      }
      break;
    case Step::Done:
      return false;
  }
  return true;
}

void SneakPrank::abort(Ctx& c) {
  c.r.motion.cancelManeuver();
  c.r.motion.stop();
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

}  // namespace troll

#endif  // HAS_WHEELS
