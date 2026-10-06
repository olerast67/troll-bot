// Troll Bot — dodge: armed for 3–5 minutes with a neutral face. When a hand comes at the
// robot (ToF under TOF_HAND_MM and closing), it mocks and blows a raspberry while it gets out
// of the way: on the Full robot with a Dodge maneuver on the wheels, on the Lite robot with a
// jerk of the head away from the hand and the ears flat back.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kArmMinMs     = 3u * 60u * 1000u;
constexpr uint32_t kArmMaxMs     = 5u * 60u * 1000u;
constexpr uint32_t kFilmArmMs    = 60000;
constexpr uint8_t  kMaxDodges    = 5;
constexpr uint32_t kSampleMs     = 150;    // ToF trend window
constexpr uint16_t kApproachMm   = 15;     // closing by this much per window = a hand coming
constexpr uint32_t kMockMs       = 1500;
constexpr uint32_t kRefractoryMs = 2500;
constexpr uint16_t kClearMm      = TOF_HAND_MM + 50;   // the view must clear before re-arming
#if HAS_WHEELS
constexpr uint32_t kDodgeMaxMs   = 3000;
#else
// Lite: the head jerk. Fast out, slow back; the ears go flat and come up with the head.
constexpr uint16_t kJerkOutMs    = 120;
constexpr uint16_t kJerkBackMs   = 500;
constexpr float    kJerkHead     = 0.9f;
#endif
constexpr float    kEarsRest     = 0.7f;
}  // namespace

float DodgePrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.9f * pu::boredomBoost(c.mood, 0.3f) * pu::fatiguePenalty(c.mood, 0.6f));
}

void DodgePrank::start(Ctx& c) {
  dodges_  = 0;
  prevTof_ = c.s.tofMm;
  armed_   = c.s.tofMm >= kClearMm;
  stepAt_  = c.now;
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.setIdle(true);
  end_.set(c.now, pu::span(c, pu::rangeMs(c, kArmMinMs, kArmMaxMs), kFilmArmMs));
  sample_.set(c.now, kSampleMs);
  step_ = Step::Armed;
}

bool DodgePrank::update(Ctx& c) {
  switch (step_) {
    case Step::Armed: {
      if (end_.due(c.now)) {
        step_ = Step::Finish;
        t_.set(c.now, 0);
        break;
      }
      if (c.s.tofMm >= kClearMm) armed_ = true;
      if (sample_.due(c.now)) {
        const bool closing = armed_ && c.s.tofMm < TOF_HAND_MM &&
                             (uint32_t)c.s.tofMm + kApproachMm < (uint32_t)prevTof_;
        prevTof_ = c.s.tofMm;
        sample_.set(c.now, kSampleMs);
        if (closing) {
          ++dodges_;
          armed_  = false;
          stepAt_ = c.now;
          c.r.face.setExpression(Expression::Mocking, 100);
          c.r.face.lookAt(pu::ownerSide(c), -0.2f, 150);
          c.r.audio.play(Sound::Raspberry, true);
          c.r.motion.gesture(Gesture::TailFlick);
#if HAS_WHEELS
          step_ = Step::Dodging;
          if (!c.r.motion.startManeuver(Maneuver::Dodge)) {
            t_.set(c.now, pu::beat(c, kMockMs));
            step_ = Step::Recover;
          }
#else
          // No wheels: the head snaps away from the owner's side, the ears go flat.
          c.r.motion.head(pu::awaySide(c) >= 0 ? kJerkHead : -kJerkHead, kJerkOutMs);
          c.r.motion.ears(0.f, 0.f, kJerkOutMs);
          t_.set(c.now, pu::beat(c, kMockMs));
          step_ = Step::Dodging;
#endif
        }
      }
      break;
    }
    case Step::Dodging:
#if HAS_WHEELS
      if (pu::pollManeuver(c, stepAt_, kDodgeMaxMs) != pu::Poll::Wait) {
        c.r.motion.stop();
        t_.set(c.now, pu::beat(c, kMockMs));
        step_ = Step::Recover;
      }
#else
      if (t_.due(c.now)) {
        c.r.motion.head(0.f, kJerkBackMs);
        c.r.motion.ears(kEarsRest, kEarsRest, kJerkBackMs);
        t_.set(c.now, pu::beat(c, kMockMs));
        step_ = Step::Recover;
      }
#endif
      break;
    case Step::Recover:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 400);
        c.r.face.lookAt(0, 0, 300);
        t_.set(c.now, kRefractoryMs);
        step_ = Step::Refractory;
      }
      break;
    case Step::Refractory:
      if (t_.due(c.now)) {
        prevTof_ = c.s.tofMm;
        sample_.set(c.now, kSampleMs);
        if (dodges_ >= kMaxDodges || end_.due(c.now)) {
          t_.set(c.now, 0);
          step_ = Step::Finish;
        } else {
          step_ = Step::Armed;
        }
      }
      break;
    case Step::Finish:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 300);
        step_ = Step::Done;
        return false;
      }
      break;
    case Step::Done:
      return false;
  }
  return true;
}

void DodgePrank::abort(Ctx& c) {
  c.r.motion.cancelManeuver();
  c.r.motion.stop();
  c.r.motion.head(0.f, 250);
  c.r.motion.ears(kEarsRest, kEarsRest, 250);
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  step_ = Step::Done;
}

}  // namespace troll
