// Troll Bot — stare: head on the owner, pupils fixed, no idle glances or blinks, for
// 40–90 seconds. Then a slow look away and a sigh, as if the owner failed a test.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kHoldMinMs  = 40000;
constexpr uint32_t kHoldMaxMs  = 90000;
constexpr uint32_t kFilmHoldMs = 3000;
constexpr uint32_t kTrackMs    = 8000;    // re-aim at the owner this often (they move)
constexpr uint32_t kAwayMs     = 2000;
}  // namespace

float StarePrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.7f * pu::boredomBoost(c.mood, 0.3f) * pu::grudgeBoost(c.mood, 0.3f));
}

void StarePrank::start(Ctx& c) {
  c.r.face.setIdle(false);              // no random glances, no breathing
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 400);
  c.r.face.lookAt(pu::ownerSide(c), 0, 400);
  c.r.motion.gesture(Gesture::LookAtOwner);
  hold_.set(c.now, pu::span(c, pu::rangeMs(c, kHoldMinMs, kHoldMaxMs), kFilmHoldMs));
  track_.set(c.now, kTrackMs);
  step_ = Step::Staring;
}

bool StarePrank::update(Ctx& c) {
  switch (step_) {
    case Step::Staring:
      if (hold_.due(c.now)) {
        c.r.motion.gesture(Gesture::LookAway);
        c.r.face.lookAt(pu::awaySide(c), 0.1f, 500);
        if (!c.quietHours) c.r.audio.play(Sound::Sigh);
        t_.set(c.now, pu::beat(c, kAwayMs));
        step_ = Step::LookAway;
      } else if (track_.due(c.now)) {
        c.r.motion.gesture(Gesture::LookAtOwner);
        c.r.face.lookAt(pu::ownerSide(c), 0, 400);
        track_.set(c.now, kTrackMs);
      }
      break;
    case Step::LookAway:
      if (t_.due(c.now)) {
        c.r.face.setIdle(true);
        step_ = Step::Done;
        return false;
      }
      break;
    case Step::Done:
      return false;
  }
  return true;
}

void StarePrank::abort(Ctx& c) {
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

}  // namespace troll
