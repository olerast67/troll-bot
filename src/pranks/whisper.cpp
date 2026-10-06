// Troll Bot — whisper: the room is quiet and the robot mumbles at the edge of hearing
// (BlaBla at WHISPER_VOLUME, face neutral, nothing moves). The owner leans in to make it
// out, or reaches over: the mumbling stops at once and the face is innocence itself. A few
// seconds later it starts again. Three to five mumbles, then the prank is over and the
// speaker volume is what it was. Both variants.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kGapMinMs      = 6000;    // silence between mumbles
constexpr uint32_t kGapMaxMs      = 15000;
constexpr uint32_t kFilmGapMs     = 1500;
constexpr uint32_t kMumbleMs      = 1400;    // BlaBla plus a tail
constexpr uint32_t kCaughtMs      = 3500;    // innocent face after being caught
constexpr uint32_t kFilmCaughtMs  = 1000;
constexpr uint32_t kArmMinMs      = 2u * 60u * 1000u;   // the prank lasts this long at most
constexpr uint32_t kArmMaxMs      = 5u * 60u * 1000u;
constexpr uint32_t kFilmArmMs     = 40000;
}  // namespace

float WhisperPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  if (c.s.talking || c.s.micEnvelope >= MIC_TALK_THRESHOLD) return 0;   // a whisper needs a quiet room
  return pu::clampScore(0.8f * pu::boredomBoost(c.mood, 0.4f) * pu::grudgeBoost(c.mood, 0.2f));
}

bool WhisperPrank::ownerComes(const Ctx& c) const {
  if (pu::anyTouch(c.s)) return true;
  if (c.s.tofMm < TOF_LEAN_IN_MM) return true;
  return c.s.radarOk && c.s.ownerPresent && c.s.ownerDistCm > 0 && c.s.ownerDistCm < OWNER_NEAR_CM / 2;
}

void WhisperPrank::restoreVolume(Ctx& c) {
  if (!quiet_) return;
  quiet_ = false;
  c.r.audio.setVolume(savedVolume_);
}

// The owner is coming (caught = true) or the mumble just ended: silence, either way.
void WhisperPrank::hush(Ctx& c, bool caught) {
  c.r.audio.stop();
  if (caught) {
    c.r.face.setExpression(Expression::Innocent, 150);
    c.r.face.lookAt(pu::ownerSide(c), 0, 200);
    c.r.motion.gesture(Gesture::EarsUp);
    t_.set(c.now, pu::span(c, kCaughtMs, kFilmCaughtMs));
    step_ = Step::Caught;
    return;
  }
  t_.set(c.now, pu::span(c, pu::rangeMs(c, kGapMinMs, kGapMaxMs), kFilmGapMs));
  step_ = Step::Gap;
}

void WhisperPrank::start(Ctx& c) {
  mumbles_     = 0;
  target_      = (uint8_t)c.rng.range(WHISPER_MUMBLES_MIN, WHISPER_MUMBLES_MAX);
  savedVolume_ = c.cfg.volume;
  quiet_       = true;
  c.r.audio.setVolume(WHISPER_VOLUME);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.setIdle(true);
  end_.set(c.now, pu::span(c, pu::rangeMs(c, kArmMinMs, kArmMaxMs), kFilmArmMs));
  t_.set(c.now, pu::span(c, pu::rangeMs(c, kGapMinMs / 2, kGapMaxMs / 2), kFilmGapMs));
  step_ = Step::Gap;
}

bool WhisperPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Gap:
      if (end_.due(c.now) || mumbles_ >= target_) {
        t_.set(c.now, 0);
        step_ = Step::Finish;
      } else if (t_.due(c.now) && !ownerComes(c)) {
        ++mumbles_;
        c.r.audio.play(Sound::BlaBla, true);     // the jaw stays still: a whisper, not a yap
        t_.set(c.now, kMumbleMs);
        step_ = Step::Mumbling;
      }
      break;
    case Step::Mumbling:
      if (ownerComes(c)) hush(c, true);
      else if (t_.due(c.now)) hush(c, false);
      break;
    case Step::Caught:
      if (t_.due(c.now)) {
        c.r.face.setExpression(Expression::Neutral, 400);
        c.r.face.lookAt(0, 0, 300);
        t_.set(c.now, pu::span(c, pu::rangeMs(c, kGapMinMs, kGapMaxMs), kFilmGapMs));
        step_ = Step::Gap;
      }
      break;
    case Step::Finish:
      if (t_.due(c.now)) {
        restoreVolume(c);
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

void WhisperPrank::abort(Ctx& c) {
  c.r.audio.stop();
  restoreVolume(c);
  c.r.motion.stop();
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  c.r.face.setIdle(true);
  step_ = Step::Done;
}

}  // namespace troll
