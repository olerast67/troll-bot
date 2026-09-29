// Troll Bot — capslock: the paired BLE keyboard does one to three small things over five
// minutes (Caps Lock, Scroll Lock, volume down, a mouse twitch) while the robot looks as
// innocent as it can. A quiet "hehe" after each one, never in quiet hours.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kTotalMs      = 5u * 60u * 1000u;
constexpr uint32_t kFilmTotalMs  = 8000;
constexpr uint32_t kFirstMinMs   = 1000;
constexpr uint32_t kFirstMaxMs   = 3000;
constexpr uint32_t kGapMinMs     = 30000;
constexpr uint32_t kGapMaxMs     = 150000;
constexpr uint32_t kFilmGapMs    = 2000;
constexpr uint32_t kAfterMs      = 1500;
constexpr HidAction kActions[] = {
  HidAction::CapsLockToggle, HidAction::VolumeDown, HidAction::MouseJiggle, HidAction::ScrollLockToggle,
};
constexpr uint8_t kActionCount = (uint8_t)(sizeof(kActions) / sizeof(kActions[0]));
}  // namespace

float CapsLockPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.8f * pu::grudgeBoost(c.mood, 1.0f));
}

void CapsLockPrank::start(Ctx& c) {
  count_   = 0;
  target_  = (uint8_t)c.rng.range(1, 3);
  lastIdx_ = 0;
  if (!c.r.comms.hidReady()) {
    step_ = Step::Done;      // no host connected: nothing to do, update() ends it at once
    return;
  }
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Innocent, 300);
  c.r.face.setIdle(true);
  end_.set(c.now, pu::span(c, kTotalMs, kFilmTotalMs));
  t_.set(c.now, pu::beat(c, pu::rangeMs(c, kFirstMinMs, kFirstMaxMs)));
  step_ = Step::Waiting;
}

bool CapsLockPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Waiting:
      if (!c.r.comms.hidReady() || end_.due(c.now)) {
        t_.set(c.now, 0);
        step_ = Step::Finish;
        break;
      }
      if (t_.due(c.now)) {
        uint8_t idx = (uint8_t)c.rng.range(0, kActionCount - 1);
        if (count_ > 0 && idx == lastIdx_) {
          // Same as last time: shift by 1..kActionCount-1 so it is guaranteed different.
          idx = (uint8_t)((idx + 1 + c.rng.range(0, kActionCount - 2)) % kActionCount);
        }
        lastIdx_ = idx;
        c.r.comms.hid(kActions[idx]);
        ++count_;
        c.r.face.lookAt(0.6f, -0.6f, 250);      // glance at the ceiling, whistling
        if (!c.quietHours) c.r.audio.play(Sound::Hehe);
        t_.set(c.now, pu::beat(c, kAfterMs));
        step_ = Step::After;
      }
      break;
    case Step::After:
      if (t_.due(c.now)) {
        c.r.face.lookAt(0, 0, 300);
        if (count_ >= target_ || end_.due(c.now)) {
          t_.set(c.now, pu::beat(c, 800));
          step_ = Step::Finish;
        } else {
          t_.set(c.now, pu::span(c, pu::rangeMs(c, kGapMinMs, kGapMaxMs), kFilmGapMs));
          step_ = Step::Waiting;
        }
      }
      break;
    case Step::Finish:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 400);
        step_ = Step::Done;
        return false;
      }
      break;
    case Step::Done:
      return false;
  }
  return true;
}

void CapsLockPrank::abort(Ctx& c) {
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  step_ = Step::Done;
}

}  // namespace troll
