// Troll Bot — telegram: one passive-aggressive message to the owner's phone. The line is
// picked by mood: high grudge draws from the grudge list, high boredom from the bored list,
// otherwise a neutral one. A few lines carry one number (grudge, boredom or message count).
#include <stdio.h>
#include "pranks/pranks.h"
#include "pranks/strings_ru.h"

namespace troll {

namespace {
constexpr uint32_t kSmugMs      = 2000;
constexpr float    kGrudgeMin   = 30;    // below this the grudge lines make no sense
constexpr float    kGrudgeSure  = 60;
constexpr float    kBoredMin    = 40;
constexpr float    kBoredSure   = 70;
constexpr float    kFmtChance   = 0.25f; // share of messages that quote a number

enum class List : uint8_t { Neutral, Bored, Grudge };

template <size_t N>
const char* pick(Ctx& c, const char* const (&list)[N]) {
  return list[c.rng.range(0, (int32_t)N - 1)];
}
}  // namespace

float TelegramPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  if (!c.r.comms.wifiUp()) return 0;
  return pu::clampScore(0.7f * pu::grudgeBoost(c.mood, 0.6f) * pu::boredomBoost(c.mood, 0.3f));
}

void TelegramPrank::compose(Ctx& c) {
  const Mood& m = c.mood;
  List list = List::Neutral;
  if (m.grudge >= kGrudgeMin && (m.grudge >= kGrudgeSure || c.rng.chance(0.5f))) list = List::Grudge;
  else if (m.boredom >= kBoredMin && (m.boredom >= kBoredSure || c.rng.chance(0.5f))) list = List::Bored;

  const bool withNumber = c.rng.chance(kFmtChance);
  switch (list) {
    case List::Grudge:
      if (withNumber) snprintf(buf_, sizeof buf_, pick(c, strings::TG_FMT_GRUDGE), (unsigned)m.grudge);
      else            snprintf(buf_, sizeof buf_, "%s", pick(c, strings::TG_GRUDGE));
      break;
    case List::Bored:
      if (withNumber) snprintf(buf_, sizeof buf_, pick(c, strings::TG_FMT_BORED), (unsigned)m.boredom);
      else            snprintf(buf_, sizeof buf_, "%s", pick(c, strings::TG_BORED));
      break;
    case List::Neutral:
      if (withNumber) snprintf(buf_, sizeof buf_, pick(c, strings::TG_FMT_NEUTRAL), (unsigned)runs + 1u);
      else            snprintf(buf_, sizeof buf_, "%s", pick(c, strings::TG_NEUTRAL));
      break;
  }
  buf_[sizeof buf_ - 1] = 0;
}

void TelegramPrank::start(Ctx& c) {
  compose(c);
  if (!c.r.comms.telegram(buf_)) {
    step_ = Step::Done;      // disabled or the queue is full: nothing happened
    return;
  }
  // Sent. A brief smug look at the owner, then back to business as usual.
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Smug, 300);
  c.r.face.lookAt(pu::ownerSide(c), 0, 300);
  if (!c.quietHours) c.r.audio.play(Sound::Hehe);
  t_.set(c.now, pu::beat(c, kSmugMs));
  step_ = Step::Sent;
}

bool TelegramPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Sent:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 400);
        c.r.face.lookAt(0, 0, 300);
        step_ = Step::Done;
        return false;
      }
      break;
    case Step::Done:
      return false;
  }
  return true;
}

void TelegramPrank::abort(Ctx& c) {
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  step_ = Step::Done;
}

}  // namespace troll
