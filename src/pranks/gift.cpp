// Troll Bot — gift (New Year pack, Settings::packNewYear): the robot looks at the owner and
// shows how long is left until New Year, from the real clock (NTP). It waits a random while,
// then the sleigh bells play, the Evil grin comes up and the screen says there will be no
// presents. Once or twice per run. Without a valid clock the countdown caption is skipped and
// only the bells and the grin remain. Both variants.
#include <stdio.h>
#include "pranks/pranks.h"
#include "pranks/strings_ru.h"

namespace troll {

namespace {
constexpr uint32_t kWaitMinMs   = 20000;   // between the countdown and the bells
constexpr uint32_t kWaitMaxMs   = 90000;
constexpr uint32_t kFilmWaitMs  = 2000;
constexpr uint32_t kPayoffMs    = 3500;    // Evil face + caption + Jingle
constexpr uint32_t kFilmPayoff  = 2200;    // long enough for the whole jingle
constexpr uint32_t kSecPerDay   = 86400;
constexpr uint32_t kSecPerHour  = 3600;
}  // namespace

float GiftPrank::score(const Ctx& c) const {
  if (!c.cfg.packNewYear) return 0;
  if (!pu::basicOk(*this, c)) return 0;
  if (!pu::ownerWithinFar(c)) return 0;
  return pu::clampScore(1.0f * pu::boredomBoost(c.mood, 0.4f) * pu::grudgeBoost(c.mood, 0.3f));
}

// The caption from the real clock. Returns false (no caption) when the clock is not valid.
bool GiftPrank::showCountdown(Ctx& c) {
  const int32_t left = c.r.comms.secondsToNewYear();
  if (left < 0) return false;
  char buf[48];
  const long days  = (long)((uint32_t)left / kSecPerDay);
  const long hours = (long)((uint32_t)left / kSecPerHour);
  int n = snprintf(buf, sizeof(buf), "%s", strings::CAP_NY_PREFIX);
  if (n < 0 || n >= (int)sizeof(buf)) return false;
  if (days >= 1) snprintf(buf + n, sizeof(buf) - (size_t)n, strings::CAP_NY_DAYS, days);
  else if (hours >= 1) snprintf(buf + n, sizeof(buf) - (size_t)n, strings::CAP_NY_HOURS, hours);
  else snprintf(buf + n, sizeof(buf) - (size_t)n, "%s", strings::CAP_NY_TODAY);
  c.r.face.showText(buf, GIFT_CAPTION_MS);
  return true;
}

void GiftPrank::start(Ctx& c) {
  payoffs_ = 0;
  target_  = (uint8_t)c.rng.range(1, 2);
  c.r.face.setScreen(true);
  c.r.face.setIdle(false);
  c.r.face.setExpression(Expression::Pleased, 400);
  c.r.motion.gesture(Gesture::LookAtOwner);
  c.r.face.lookAt(pu::ownerSide(c), 0, 400);
  const bool shown = showCountdown(c);
  t_.set(c.now, shown ? pu::beat(c, GIFT_CAPTION_MS) : pu::beat(c, 1000));
  step_ = Step::Countdown;
}

bool GiftPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Countdown:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 400);
        c.r.face.lookAt(0, 0, 300);
        c.r.face.setIdle(true);
        t_.set(c.now, pu::span(c, pu::rangeMs(c, kWaitMinMs, kWaitMaxMs), kFilmWaitMs));
        step_ = Step::Wait;
      }
      break;
    case Step::Wait:
      if (t_.due(c.now)) {
        ++payoffs_;
        c.r.face.setIdle(false);
        c.r.audio.play(Sound::Jingle, true);
        c.r.face.setExpression(Expression::Evil, 200);
        c.r.face.lookAt(pu::ownerSide(c), 0, 200);
        c.r.face.showText(strings::CAP_NO_GIFTS, (uint16_t)kPayoffMs);
        c.r.motion.gesture(Gesture::TailWag);
        t_.set(c.now, pu::span(c, kPayoffMs, kFilmPayoff));
        step_ = Step::Payoff;
      }
      break;
    case Step::Payoff:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 500);
        c.r.face.lookAt(0, 0, 400);
        c.r.face.setIdle(true);
        if (payoffs_ >= target_) {
          t_.set(c.now, 0);
          step_ = Step::Finish;
        } else {
          t_.set(c.now, pu::span(c, pu::rangeMs(c, kWaitMinMs, kWaitMaxMs), kFilmWaitMs));
          step_ = Step::Wait;
        }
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

void GiftPrank::abort(Ctx& c) {
  c.r.audio.stop();
  c.r.motion.stop();
  c.r.face.showText("", 0);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

}  // namespace troll
