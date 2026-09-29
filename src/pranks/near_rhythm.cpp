// Troll Bot — near_rhythm: a beep exactly every 60 s, ten times. The owner starts to expect
// the eleventh. It never comes. Then, 20–40 s after the empty slot, one more.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kPeriodMs     = 60000;
constexpr uint32_t kFilmPeriodMs = 1500;
constexpr uint8_t  kBeeps        = 10;
constexpr uint32_t kExtraMinMs   = 20000;
constexpr uint32_t kExtraMaxMs   = 40000;
constexpr uint32_t kFilmExtraMin = 1000;
constexpr uint32_t kFilmExtraMax = 2000;
constexpr uint32_t kTailMs       = 600;
}  // namespace

float NearRhythmPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.8f * pu::boredomBoost(c.mood, 0.7f));
}

void NearRhythmPrank::start(Ctx& c) {
  beeps_ = 0;
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.setIdle(true);
  t_.set(c.now, 0);            // the first beep goes out on the first tick
  step_ = Step::Beeping;
}

bool NearRhythmPrank::update(Ctx& c) {
  const uint32_t period = pu::span(c, kPeriodMs, kFilmPeriodMs);
  switch (step_) {
    case Step::Beeping:
      if (t_.due(c.now)) {
        c.r.audio.play(Sound::Beep);
        ++beeps_;
        t_.set(c.now, period);
        if (beeps_ >= kBeeps) step_ = Step::Skip;   // the next slot stays silent
      }
      break;
    case Step::Skip:
      if (t_.due(c.now)) {
        const uint32_t extra = c.filmMode ? pu::rangeMs(c, kFilmExtraMin, kFilmExtraMax)
                                          : pu::rangeMs(c, kExtraMinMs, kExtraMaxMs);
        t_.set(c.now, extra);
        step_ = Step::Extra;
      }
      break;
    case Step::Extra:
      if (t_.due(c.now)) {
        c.r.audio.play(Sound::Beep);
        t_.set(c.now, kTailMs);
        step_ = Step::Tail;
      }
      break;
    case Step::Tail:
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

void NearRhythmPrank::abort(Ctx& c) {
  (void)c;
  step_ = Step::Done;
}

}  // namespace troll
