// Troll Bot — mimic: armed for five minutes. While the owner talks, the jaw flaps and the
// robot goes bla-bla-bla with a mocking face; the moment they stop, so does it. Innocent.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kArmMs        = 5u * 60u * 1000u;
constexpr uint32_t kFilmArmMs    = 60000;
constexpr uint32_t kYapEveryMs   = 1600;
constexpr uint32_t kSilentMs     = 800;    // talking flag low this long = they stopped
constexpr uint32_t kCooldownMs   = 1500;
constexpr uint8_t  kMaxEpisodes  = 8;
constexpr uint32_t kMaxEpisodeMs = 8000;   // one mocking episode never lasts longer
// The robot does not hear the owner while it mocks: the microphone is muted while the speaker
// or a servo runs and 400 ms after (hal/sensors.cpp), and `talking` needs another 700 ms of
// speech to rise again (hal/mic.cpp). For that long after our own noise a low `talking` flag
// says nothing about the owner: no "they stopped" verdict, no repeat.
constexpr uint32_t kDeafMs       = 1200;
}  // namespace

float MimicPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.8f * pu::boredomBoost(c.mood, 0.6f));
}

void MimicPrank::start(Ctx& c) {
  episodes_       = 0;
  silentTracking_ = false;
  silentAt_       = 0;
  episodeAt_      = c.now;
  quietAt_        = c.now;
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.setIdle(true);
  end_.set(c.now, pu::span(c, kArmMs, kFilmArmMs));
  step_ = Step::Armed;
}

bool MimicPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Armed:
      if (end_.due(c.now)) {
        t_.set(c.now, 0);
        step_ = Step::Finish;
      } else if (c.s.talking) {
        ++episodes_;
        silentTracking_ = false;
        c.r.face.setExpression(Expression::Mocking, 150);
        c.r.face.lookAt(pu::ownerSide(c), 0, 200);
        c.r.motion.gesture(Gesture::Yap);
        c.r.audio.play(Sound::BlaBla);
        yap_.set(c.now, kYapEveryMs);
        episodeAt_ = c.now;
        quietAt_   = c.now;
        step_ = Step::Mocking;
      }
      break;
    case Step::Mocking: {
      const bool own = c.r.audio.busy() || c.r.motion.gestureBusy();
      if (own) quietAt_ = c.now;                   // our own voice and jaw
      const bool deaf = own || elapsed(c.now, quietAt_) < kDeafMs;
      if (end_.due(c.now)) {
        // The arming time is over, whatever the room sounds like.
        c.r.face.setExpression(Expression::Neutral, 200);
        c.r.face.lookAt(0, 0, 200);
        t_.set(c.now, 0);
        step_ = Step::Finish;
      } else if (elapsed(c.now, episodeAt_) >= kMaxEpisodeMs) {
        // A call, music, a video: do not yap along for ever.
        c.r.face.setExpression(Expression::Neutral, 200);
        c.r.face.lookAt(0, 0, 200);
        t_.set(c.now, kCooldownMs);
        step_ = Step::Cool;
      } else if (deaf) {
        silentTracking_ = false;                   // cannot tell: keep the face, wait
      } else if (!c.s.talking) {
        if (!silentTracking_) {
          silentTracking_ = true;
          silentAt_       = c.now;
        } else if (elapsed(c.now, silentAt_) >= kSilentMs) {
          // They stopped. Instantly neutral: "what? I didn't say anything."
          c.r.face.setExpression(Expression::Neutral, 200);
          c.r.face.lookAt(0, 0, 200);
          t_.set(c.now, kCooldownMs);
          step_ = Step::Cool;
        }
      } else {
        silentTracking_ = false;                   // they are still at it: once more
        if (yap_.due(c.now)) {
          c.r.motion.gesture(Gesture::Yap);
          c.r.audio.play(Sound::BlaBla);
          yap_.set(c.now, kYapEveryMs);
          quietAt_ = c.now;
        }
      }
      break;
    }
    case Step::Cool:
      if (t_.due(c.now)) {
        if (episodes_ >= kMaxEpisodes || end_.due(c.now)) {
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

void MimicPrank::abort(Ctx& c) {
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  step_ = Step::Done;
}

}  // namespace troll
