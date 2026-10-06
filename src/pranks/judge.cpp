// Troll Bot — judge: the owner has been talking for a while (JUDGE_TALK_MS of the microphone's
// "talking" flag, short pauses allowed). The head turns to them, slowly, the Suspicious
// side-eye settles on them and stays. Then one long sigh, and the robot looks away as if it
// has heard enough. Both variants: head servo, screen, speaker.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kArmMinMs    = 3u * 60u * 1000u;   // waits this long for a talker at most
constexpr uint32_t kArmMaxMs    = 6u * 60u * 1000u;
constexpr uint32_t kFilmArmMs   = 30000;
constexpr uint16_t kTurnMs      = 1800;    // the slow head turn
constexpr uint32_t kHoldMinMs   = 4000;
constexpr uint32_t kHoldMaxMs   = 8000;
constexpr uint32_t kSighMs      = 2200;    // the sigh plus the look away
}  // namespace

float JudgePrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  if (!pu::ownerWithinFar(c)) return 0;
  // Somebody is already talking: the best moment to arm. Otherwise it waits in the background.
  return pu::clampScore((c.s.talking ? 1.2f : 0.6f) * pu::grudgeBoost(c.mood, 0.4f) *
                        pu::boredomBoost(c.mood, 0.2f));
}

void JudgePrank::start(Ctx& c) {
  talkSince_ = 0;
  silentAt_  = 0;
  talking_   = false;
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.setIdle(true);
  end_.set(c.now, pu::span(c, pu::rangeMs(c, kArmMinMs, kArmMaxMs), kFilmArmMs));
  step_ = Step::Listen;
}

bool JudgePrank::update(Ctx& c) {
  switch (step_) {
    case Step::Listen: {
      if (end_.due(c.now)) {
        step_ = Step::Done;
        return false;                       // nobody talked long enough: nothing happened
      }
      // Accumulated talking with short pauses forgiven. The microphone is muted while the
      // robot itself makes noise, which only delays the verdict.
      if (c.s.talking) {
        if (talkSince_ == 0) talkSince_ = c.now ? c.now : 1;
        silentAt_ = 0;
        talking_ = true;
      } else if (talking_) {
        if (silentAt_ == 0) silentAt_ = c.now ? c.now : 1;
        if (elapsed(c.now, silentAt_) > (uint32_t)JUDGE_SILENCE_RESET_MS) {
          talkSince_ = 0;
          silentAt_ = 0;
          talking_ = false;
        }
      }
      const uint32_t need = c.filmMode ? JUDGE_TALK_FILM_MS : JUDGE_TALK_MS;
      if (talkSince_ != 0 && elapsed(c.now, talkSince_) >= need) {
        c.r.face.setIdle(false);
        c.r.motion.head(pu::ownerSide(c), kTurnMs);          // slowly, the way a cat turns
        c.r.face.lookAt(pu::ownerSide(c), 0, kTurnMs);
        c.r.face.setExpression(Expression::Suspicious, kTurnMs);
        t_.set(c.now, pu::beat(c, kTurnMs));
        step_ = Step::Turn;
      }
      break;
    }
    case Step::Turn:
      if (t_.due(c.now)) {
        c.r.motion.gesture(Gesture::EarsBack);
        t_.set(c.now, pu::beat(c, pu::rangeMs(c, kHoldMinMs, kHoldMaxMs)));
        step_ = Step::Hold;
      }
      break;
    case Step::Hold:
      if (t_.due(c.now)) {
        if (!c.quietHours) c.r.audio.play(Sound::Sigh);
        c.r.motion.gesture(Gesture::LookAway);
        c.r.face.setExpression(Expression::Bored, 600);
        c.r.face.lookAt(pu::awaySide(c), 0.1f, 600);
        t_.set(c.now, pu::beat(c, kSighMs));
        step_ = Step::Sigh;
      }
      break;
    case Step::Sigh:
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

void JudgePrank::abort(Ctx& c) {
  c.r.motion.stop();
  c.r.motion.head(0.f, 250);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

}  // namespace troll
