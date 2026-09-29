// Troll Bot — no_off: the fake power button. Never scheduled (score 0); the brain forces
// it on FakeButton. Three presses, three stages:
//   1. Innocent "ты серьёзно?" and a head shake.
//   2. Screen off for two seconds... and back on, smug, "hehe".
//   3. Fake off: screen dark, servos limp. 40 s later one beep, an evil grin, then neutral
//      as if nothing happened.
// Presses are edge-detected from c.s.fakeButton; the press that summoned the prank counts.
#include "pranks/pranks.h"
#include "pranks/strings_ru.h"

namespace troll {

namespace {
constexpr uint32_t kWaitPressMs     = 30000;   // give up waiting for the next press
constexpr uint32_t kFilmWaitPressMs = 15000;
constexpr uint32_t kDarkMs          = 2000;
constexpr uint32_t kFakeOffMs       = 40000;
constexpr uint32_t kFilmFakeOffMs   = 3000;    // the fake-off must still read as "off" on camera
constexpr uint32_t kGrinMs          = 1500;
constexpr uint32_t kTextMs          = 2500;
constexpr uint32_t kSummonGuardMs   = 300;     // the summoning press is not counted again
}  // namespace

float NoOffPrank::score(const Ctx& c) const {
  (void)c;
  return 0;     // only via forcePrank from the brain
}

void NoOffPrank::start(Ctx& c) {
  // The brain starts us from the FakeButton event, before it has copied the snapshot that
  // carries the press: c.s.fakeButton is still stale here. Assume the button is down (a start
  // from the panel clears this on the first update) and ignore edges for a moment.
  prevBtn_   = true;
  startedAt_ = c.now;
  presses_   = 1;
  c.r.motion.cancelManeuver();
  c.r.motion.stop();
  c.r.face.setIdle(false);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Innocent, 200);
  c.r.face.lookAt(pu::ownerSide(c), -0.2f, 200);
  c.r.face.showText(strings::CAP_SERIOUSLY, kTextMs);
  c.r.motion.gesture(Gesture::HeadShake);
  wait_.set(c.now, pu::span(c, kWaitPressMs, kFilmWaitPressMs));
  step_ = Step::WaitPress;
}

void NoOffPrank::stage2(Ctx& c) {
  c.r.face.setScreen(false);
  t_.set(c.now, pu::beat(c, kDarkMs));
  step_ = Step::Dark;
}

void NoOffPrank::stage3(Ctx& c) {
  c.r.face.setScreen(false);
  c.r.audio.stop();
  c.r.motion.relax();
  t_.set(c.now, pu::span(c, kFakeOffMs, kFilmFakeOffMs));
  step_ = Step::FakeOff;
}

void NoOffPrank::payoff(Ctx& c) {
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Evil, 0);
  c.r.face.lookAt(pu::ownerSide(c), -0.2f, 100);
  c.r.audio.play(Sound::Beep);
  t_.set(c.now, pu::beat(c, kGrinMs));
  step_ = Step::Payoff;
}

bool NoOffPrank::update(Ctx& c) {
  const bool edge = c.s.fakeButton && !prevBtn_ && elapsed(c.now, startedAt_) >= kSummonGuardMs;
  prevBtn_ = c.s.fakeButton;
  if (edge) ++presses_;

  switch (step_) {
    case Step::WaitPress:
      if (edge) {
        if (presses_ == 2) stage2(c);
        else stage3(c);
      } else if (wait_.due(c.now)) {
        // They gave up. Back to neutral, the button "did nothing".
        c.r.face.setExpression(Expression::Neutral, 400);
        c.r.face.lookAt(0, 0, 300);
        t_.set(c.now, pu::beat(c, 500));
        step_ = Step::Finish;
      }
      break;
    case Step::Dark:
      if (edge) {
        stage3(c);                    // impatient: straight to the fake off
      } else if (t_.due(c.now)) {
        c.r.face.setScreen(true);
        c.r.face.setExpression(Expression::Smug, 150);
        c.r.face.lookAt(pu::ownerSide(c), -0.2f, 200);
        c.r.face.showText(strings::CAP_NOPE, kTextMs);
        c.r.audio.play(Sound::Hehe);
        wait_.set(c.now, pu::span(c, kWaitPressMs, kFilmWaitPressMs));
        step_ = Step::WaitPress;
      }
      break;
    case Step::FakeOff:
      if (edge || t_.due(c.now)) payoff(c);    // another press only brings the payoff sooner
      break;
    case Step::Payoff:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 500);
        c.r.face.lookAt(0, 0, 300);
        c.r.face.setIdle(true);
        t_.set(c.now, pu::beat(c, 600));
        step_ = Step::Finish;
      }
      break;
    case Step::Finish:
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

void NoOffPrank::abort(Ctx& c) {
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

}  // namespace troll
