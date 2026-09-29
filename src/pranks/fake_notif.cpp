// Troll Bot — fake_notif: when the owner is present, sitting still, and the room is quiet,
// one phone "ding" with an innocent face. Two to four times over ten minutes. They will
// check the phone every single time.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kTotalMs      = 10u * 60u * 1000u;
constexpr uint32_t kFilmTotalMs  = 30000;
constexpr uint32_t kFirstMinMs   = 5000;
constexpr uint32_t kFirstMaxMs   = 40000;
constexpr uint32_t kGapMinMs     = 90000;
constexpr uint32_t kGapMaxMs     = 240000;
constexpr uint32_t kFilmGapMs    = 3000;
constexpr uint32_t kFilmQuietMs  = 1000;
constexpr uint32_t kInnocentMs   = 2500;
}  // namespace

float FakeNotifPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.8f * pu::boredomBoost(c.mood, 0.5f));
}

void FakeNotifPrank::start(Ctx& c) {
  count_         = 0;
  target_        = (uint8_t)c.rng.range(2, 4);
  quietTracking_ = false;
  quietAt_       = 0;
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.setIdle(true);
  end_.set(c.now, pu::span(c, kTotalMs, kFilmTotalMs));
  next_.set(c.now, pu::span(c, pu::rangeMs(c, kFirstMinMs, kFirstMaxMs), kFilmGapMs));
  step_ = Step::Waiting;
}

bool FakeNotifPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Waiting:
      if (end_.due(c.now)) {
        step_ = Step::Done;
        return false;
      }
      if (next_.due(c.now)) {
        quietTracking_ = false;
        step_ = Step::Ready;
      }
      break;
    case Step::Ready: {
      if (end_.due(c.now)) {
        step_ = Step::Done;
        return false;
      }
      if (c.s.micEnvelope < MIC_TALK_THRESHOLD) {
        if (!quietTracking_) {
          quietTracking_ = true;
          quietAt_       = c.now;
        }
      } else {
        quietTracking_ = false;
      }
      const bool still = !c.s.radarOk || !c.s.ownerMoving;
      const bool quiet = quietTracking_ &&
                         elapsed(c.now, quietAt_) >= pu::span(c, MIC_QUIET_MS, kFilmQuietMs);
      if (c.ownerHere && still && quiet) {
        c.r.audio.play(Sound::Notification);
        c.r.face.setExpression(Expression::Innocent, 150);
        c.r.face.lookAt(0.5f, -0.5f, 300);     // "hm? not me, I'm looking at the ceiling"
        ++count_;
        t_.set(c.now, pu::beat(c, kInnocentMs));
        step_ = Step::Ding;
      }
      break;
    }
    case Step::Ding:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 400);
        c.r.face.lookAt(0, 0, 300);
        if (count_ >= target_) {
          step_ = Step::Done;
          return false;
        }
        next_.set(c.now, pu::span(c, pu::rangeMs(c, kGapMinMs, kGapMaxMs), kFilmGapMs));
        step_ = Step::Waiting;
      }
      break;
    case Step::Done:
      return false;
  }
  return true;
}

void FakeNotifPrank::abort(Ctx& c) {
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  step_ = Step::Done;
}

}  // namespace troll
