// Troll Bot — edge_peek: drive to the edge, hang the nose over it and hold a long
// suspicious stare at the owner ("I could, you know"). Then back off, smug.
#include "pranks/pranks.h"

#if HAS_WHEELS   // the chassis pranks exist only on the Full robot

namespace troll {

namespace {
constexpr uint32_t kPeekMaxMs     = 30000;
constexpr uint32_t kOverEdgeHoldMs = 800;    // nose over the edge this long = in position
constexpr uint32_t kStareMinMs    = 10000;
constexpr uint32_t kStareMaxMs    = 20000;
constexpr uint32_t kFilmStareMs   = 2000;
constexpr uint32_t kTrackMs       = 5000;    // re-aim the head at the owner this often
constexpr uint32_t kBackMaxMs     = 6000;
constexpr uint32_t kSmugMs        = 1800;
constexpr float    kRetreatCm     = 4.0f;
}  // namespace

float EdgePeekPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.8f * pu::boredomBoost(c.mood, 0.2f) * pu::fatiguePenalty(c.mood, 0.6f));
}

void EdgePeekPrank::start(Ctx& c) {
  failed_   = false;
  overEdge_ = false;
  stepAt_   = c.now;
  c.r.face.setIdle(false);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.lookAt(0, 0.6f, 300);    // eyes down: looking at the drop
  step_ = Step::Peek;
  if (!c.r.motion.startManeuver(Maneuver::EdgePeek)) {
    failed_ = true;
    retreat(c);
  }
}

void EdgePeekPrank::stare(Ctx& c) {
  c.r.motion.gesture(Gesture::LookAtOwner);
  c.r.face.setExpression(Expression::Suspicious, 400);
  c.r.face.lookAt(pu::ownerSide(c), 0, 400);
  t_.set(c.now, pu::span(c, pu::rangeMs(c, kStareMinMs, kStareMaxMs), kFilmStareMs));
  track_.set(c.now, kTrackMs);
  step_ = Step::Stare;
}

void EdgePeekPrank::retreat(Ctx& c) {
  c.r.motion.cancelManeuver();
  c.r.motion.stop();
  stepAt_ = c.now;
  step_   = Step::Retreat;
  c.r.face.setExpression(failed_ ? Expression::Neutral : Expression::Smug, 300);
  if (!c.r.motion.startManeuver(Maneuver::Backward, kRetreatCm)) {
    t_.set(c.now, pu::beat(c, kSmugMs));
    step_ = Step::Hold;
  }
}

bool EdgePeekPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Peek: {
      const pu::Poll p = pu::pollManeuver(c, stepAt_, kPeekMaxMs);
      if (p == pu::Poll::Done) {
        stare(c);
      } else if (p == pu::Poll::Failed) {
        failed_ = true;
        retreat(c);
      } else if (pu::frontCliff(c.s)) {
        // The maneuver may hold the pose indefinitely: once the nose has been over the
        // edge for a moment we are in position, leave the maneuver holding and stare.
        if (!overEdge_) {
          overEdge_   = true;
          overEdgeAt_ = c.now;
        } else if (elapsed(c.now, overEdgeAt_) >= kOverEdgeHoldMs) {
          stare(c);
        }
      } else {
        overEdge_ = false;
      }
      break;
    }
    case Step::Stare:
      if (t_.due(c.now)) {
        retreat(c);
      } else if (track_.due(c.now)) {
        c.r.motion.gesture(Gesture::LookAtOwner);
        c.r.face.lookAt(pu::ownerSide(c), 0, 400);
        track_.set(c.now, kTrackMs);
      }
      break;
    case Step::Retreat:
      if (pu::pollManeuver(c, stepAt_, kBackMaxMs) != pu::Poll::Wait) {
        c.r.motion.stop();
        c.r.face.lookAt(pu::ownerSide(c), -0.2f, 300);
        t_.set(c.now, pu::beat(c, kSmugMs));
        step_ = Step::Hold;
      }
      break;
    case Step::Hold:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 400);
        c.r.face.lookAt(0, 0, 300);
        c.r.face.setIdle(true);
        t_.set(c.now, pu::beat(c, 500));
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

void EdgePeekPrank::abort(Ctx& c) {
  c.r.motion.cancelManeuver();
  c.r.motion.stop();
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

}  // namespace troll

#endif  // HAS_WHEELS
