// Troll Bot — cat_mug: go to the desk edge, follow it until something stands in front of
// the paw, look the owner in the eye, wind up, glance once more, push. Cat logic.
#include "pranks/pranks.h"
#include "pranks/strings_ru.h"

#if HAS_WHEELS   // the chassis pranks exist only on the Full robot

namespace troll {

namespace {
constexpr uint32_t kGoToEdgeMaxMs = 20000;
constexpr uint32_t kAlignMaxMs    = 15000;
constexpr uint32_t kFollowMaxMs   = 25000;   // spec: 25 s without an object → fail
constexpr uint32_t kBackwardMaxMs = 6000;
constexpr uint32_t kGestureMaxMs  = 2500;
constexpr uint32_t kSettleMs      = 600;     // ToF settle after the swipe (sensor time, not a beat)
constexpr float    kRetreatCm     = 5.0f;
constexpr uint16_t kGoneMm        = TOF_OBJECT_MM + 40;
}  // namespace

float CatMugPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  // Revenge prank: grudge pushes it up, fatigue pulls every wheel prank down.
  return pu::clampScore(1.0f * pu::grudgeBoost(c.mood, 0.8f) * pu::fatiguePenalty(c.mood, 0.6f));
}

void CatMugPrank::start(Ctx& c) {
  failed_ = false;
  c.r.face.setIdle(false);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Scheming, 300);
  c.r.motion.gesture(Gesture::PawRetract);
  enter(c, Step::GoToEdge);
}

void CatMugPrank::enter(Ctx& c, Step s) {
  step_   = s;
  stepAt_ = c.now;
  switch (s) {
    case Step::GoToEdge:
      if (!c.r.motion.startManeuver(Maneuver::GoToEdge)) fail(c);
      break;
    case Step::AlignEdge:
      if (!c.r.motion.startManeuver(Maneuver::AlignEdgeRight)) fail(c);
      break;
    case Step::FollowEdge:
      // param = timeout in seconds for the maneuver; we also keep our own 25 s guard.
      if (!c.r.motion.startManeuver(Maneuver::FollowEdge, kFollowMaxMs / 1000.0f)) fail(c);
      break;
    case Step::LookAtOwner:
      c.r.motion.stop();
      c.r.motion.gesture(Gesture::LookAtOwner);
      c.r.face.setExpression(Expression::Scheming, 200);
      c.r.face.lookAt(pu::ownerSide(c), -0.2f, 250);
      break;
    case Step::Beat:
      t_.set(c.now, pu::beat(c, pu::rangeMs(c, 1000, 2000)));
      break;
    case Step::Windup:
      c.r.face.lookAt(0.7f, 0.5f, 200);            // eyes down to the paw
      c.r.motion.gesture(Gesture::PawWindup);
      break;
    case Step::Glance:
      c.r.face.lookAt(pu::ownerSide(c), -0.2f, 150);   // one last look: are you watching?
      t_.set(c.now, pu::beat(c, 700));
      break;
    case Step::Swipe:
      c.r.face.lookAt(0.7f, 0.5f, 100);
      c.r.motion.gesture(Gesture::PawSwipe);
      t_.set(c.now, kSettleMs);
      break;
    case Step::Success:
      c.r.face.setExpression(Expression::Evil, 150);
      c.r.face.lookAt(pu::ownerSide(c), 0, 200);
      c.r.audio.play(Sound::EvilLaugh);
      c.r.motion.gesture(Gesture::TailWag);
      c.r.face.showText(strings::CAP_OOPS, 1500);
      t_.set(c.now, pu::beat(c, 2200));
      break;
    case Step::Retract:
      c.r.motion.gesture(Gesture::PawRetract);
      break;
    case Step::Retreat:
      break;   // entered through fail()
    case Step::Finish:
      c.r.face.setExpression(Expression::Neutral, 400);
      c.r.face.lookAt(0, 0, 300);
      c.r.face.setIdle(true);
      t_.set(c.now, pu::beat(c, failed_ ? 1500 : 800));
      break;
    case Step::Done:
      break;
  }
}

void CatMugPrank::fail(Ctx& c) {
  failed_ = true;
  c.r.motion.cancelManeuver();
  c.r.motion.stop();
  c.r.audio.play(Sound::Snort);
  c.r.face.setExpression(Expression::Offended, 250);
  c.r.face.lookAt(pu::awaySide(c), 0, 300);
  c.r.motion.gesture(Gesture::PawRetract);
  step_   = Step::Retreat;
  stepAt_ = c.now;
  if (!c.r.motion.startManeuver(Maneuver::Backward, kRetreatCm)) enter(c, Step::Finish);
}

bool CatMugPrank::update(Ctx& c) {
  switch (step_) {
    case Step::GoToEdge: {
      const pu::Poll p = pu::pollManeuver(c, stepAt_, kGoToEdgeMaxMs);
      if (p == pu::Poll::Done) enter(c, Step::AlignEdge);
      else if (p == pu::Poll::Failed) fail(c);
      break;
    }
    case Step::AlignEdge: {
      const pu::Poll p = pu::pollManeuver(c, stepAt_, kAlignMaxMs);
      if (p == pu::Poll::Done) enter(c, Step::FollowEdge);
      else if (p == pu::Poll::Failed) fail(c);
      break;
    }
    case Step::FollowEdge: {
      const pu::Poll p = pu::pollManeuver(c, stepAt_, kFollowMaxMs);
      if (p == pu::Poll::Done) enter(c, Step::LookAtOwner);
      else if (p == pu::Poll::Failed) fail(c);
      break;
    }
    case Step::LookAtOwner:
      if (pu::gestureDone(c, stepAt_, kGestureMaxMs)) enter(c, Step::Beat);
      break;
    case Step::Beat:
      if (t_.due(c.now)) enter(c, Step::Windup);
      break;
    case Step::Windup:
      if (pu::gestureDone(c, stepAt_, kGestureMaxMs)) enter(c, Step::Glance);
      break;
    case Step::Glance:
      if (t_.due(c.now)) enter(c, Step::Swipe);
      break;
    case Step::Swipe:
      if (t_.due(c.now)) {
        if (c.s.tofMm > kGoneMm) enter(c, Step::Success);
        else fail(c);
      }
      break;
    case Step::Success:
      if (t_.due(c.now)) enter(c, Step::Retract);
      break;
    case Step::Retract:
      if (pu::gestureDone(c, stepAt_, 1500)) enter(c, Step::Finish);
      break;
    case Step::Retreat:
      if (pu::pollManeuver(c, stepAt_, kBackwardMaxMs) != pu::Poll::Wait) enter(c, Step::Finish);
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

void CatMugPrank::abort(Ctx& c) {
  c.r.motion.cancelManeuver();
  c.r.motion.stop();
  c.r.motion.gesture(Gesture::PawRetract);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

}  // namespace troll

#endif  // HAS_WHEELS
