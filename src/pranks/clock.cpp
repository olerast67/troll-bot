// Troll Bot — clock: the false alarm. The robot sits with a neutral face, then glances at the
// owner, and the screen turns into a huge countdown: 10, 9, 8 ... one tick a second, the
// Scheming squint behind the digits. Zero. A beat of nothing. The most innocent face it has.
// Nothing happened, nothing was going to happen. Both variants (screen, buzzer, head).
#include <stdio.h>
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kWaitMinMs    = 10000;   // the random moment: 10–60 s after the start
constexpr uint32_t kWaitMaxMs    = 60000;
constexpr uint32_t kFilmWaitMs   = 1000;
constexpr uint32_t kGlanceMs     = 1200;    // the beat: look at the owner before the digits
constexpr uint32_t kNothingMs    = 2500;    // zero on the screen, nothing happens
constexpr uint32_t kInnocentMs   = 3000;
constexpr uint16_t kDigitMs      = (uint16_t)(CLOCK_TICK_MS + 150);   // caption outlives the tick
}  // namespace

float ClockPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  if (!pu::ownerWithinFar(c)) return 0;     // the digits have to be seen
  return pu::clampScore(0.8f * pu::boredomBoost(c.mood, 0.5f) * pu::grudgeBoost(c.mood, 0.2f));
}

void ClockPrank::showDigit(Ctx& c) {
  char buf[8];
  snprintf(buf, sizeof(buf), "%d", (int)digit_);
  c.r.face.showText(buf, kDigitMs);
  c.r.audio.play(Sound::Tick, true);
}

void ClockPrank::start(Ctx& c) {
  digit_ = 0;
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.setIdle(true);
  t_.set(c.now, pu::span(c, pu::rangeMs(c, kWaitMinMs, kWaitMaxMs), kFilmWaitMs));
  step_ = Step::Wait;
}

bool ClockPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Wait:
      if (t_.due(c.now)) {
        c.r.face.setIdle(false);
        c.r.motion.gesture(Gesture::LookAtOwner);
        c.r.face.lookAt(pu::ownerSide(c), 0, 300);
        c.r.face.setExpression(Expression::Scheming, 300);
        t_.set(c.now, pu::beat(c, kGlanceMs));
        step_ = Step::Glance;
      }
      break;
    case Step::Glance:
      if (t_.due(c.now)) {
        digit_ = (int8_t)(c.filmMode ? CLOCK_COUNT_FILM_FROM : CLOCK_COUNT_FROM);
        c.r.face.lookAt(0, 0, 200);
        showDigit(c);
        t_.set(c.now, CLOCK_TICK_MS);
        step_ = Step::Count;
      }
      break;
    case Step::Count:
      if (t_.due(c.now)) {
        if (digit_ <= 0) {
          t_.set(c.now, pu::beat(c, kNothingMs));
          step_ = Step::Nothing;
        } else {
          --digit_;
          showDigit(c);
          t_.set(c.now, CLOCK_TICK_MS);
        }
      }
      break;
    case Step::Nothing:
      if (t_.due(c.now)) {
        c.r.face.showText("", 0);                // the zero goes away, nothing else does
        c.r.face.setExpression(Expression::Innocent, 400);
        c.r.face.lookAt(pu::ownerSide(c), 0, 400);
        c.r.motion.gesture(Gesture::EarsUp);
        t_.set(c.now, pu::beat(c, kInnocentMs));
        step_ = Step::Innocent;
      }
      break;
    case Step::Innocent:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 500);
        c.r.face.lookAt(0, 0, 400);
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

void ClockPrank::abort(Ctx& c) {
  c.r.audio.stop();
  c.r.face.showText("", 0);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

}  // namespace troll
