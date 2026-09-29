// Troll Bot — echo: armed for five minutes. Every clap is answered, after a short pause,
// with the same number of beeps. Shouting gets a mocking bla-bla-bla.
//
// A clap is a micPeak spike (> MIC_CLAP_THRESHOLD) that comes out of a quiet room and is over
// within 150 ms; a shout crosses the same threshold but stays loud, so it is left to the
// "loud" branch. Claps have a 400 ms refractory and are counted within a 1.2 s window that
// closes early once 700 ms pass after the last clap.
//
// Nothing moves and nothing sounds while the claps are counted: the microphone is muted while
// a servo or the buzzer runs (hal/sensors.cpp), a gesture on the first clap would swallow the
// second and the third one.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kArmMs         = 5u * 60u * 1000u;
constexpr uint32_t kFilmArmMs     = 60000;
constexpr uint32_t kClapRefrMs    = 400;
constexpr uint32_t kSpikeMaxMs    = 150;    // a clap is over within this, a shout is not
constexpr uint16_t kQuietEnv      = MIC_LOUD_THRESHOLD / 2;   // a clap comes out of a quiet room
constexpr uint32_t kWindowMs      = 1200;
constexpr uint32_t kLastGapMs     = 700;
constexpr uint32_t kAnswerDelayMs = 400;
constexpr uint32_t kBeepGapMs     = 200;
constexpr uint8_t  kMaxBeeps      = 6;
constexpr uint32_t kLoudHoldMs    = 250;    // envelope must stay loud this long (a clap is shorter)
constexpr uint32_t kLoudRefrMs    = 3000;
constexpr uint32_t kMockMs        = 1200;
}  // namespace

float EchoPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.8f * pu::boredomBoost(c.mood, 0.6f));
}

void EchoPrank::start(Ctx& c) {
  hadClap_ = hadLoud_ = loudTracking_ = mocking_ = false;
  lastClapAt_ = firstClapAt_ = loudSince_ = lastLoudAt_ = 0;
  claps_ = toSend_ = 0;
  spike_   = false;
  spikeAt_ = 0;
  prevEnv_ = c.s.micEnvelope;
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.setIdle(true);
  end_.set(c.now, pu::span(c, kArmMs, kFilmArmMs));
  step_ = Step::Armed;
}

bool EchoPrank::clapNow(const Ctx& c) {
  bool clap = false;
  if (!spike_) {
    if (c.s.micPeak > MIC_CLAP_THRESHOLD && prevEnv_ < kQuietEnv &&
        (!hadClap_ || elapsed(c.now, lastClapAt_) >= kClapRefrMs)) {
      spike_   = true;
      spikeAt_ = c.now;
    }
  } else if (c.s.micPeak < MIC_TALK_THRESHOLD) {
    clap   = elapsed(c.now, spikeAt_) <= kSpikeMaxMs;   // gone in time: a clap
    spike_ = false;
  } else if (elapsed(c.now, spikeAt_) > kSpikeMaxMs) {
    spike_ = false;                                     // still loud: shouting, music
  }
  prevEnv_ = c.s.micEnvelope;
  return clap;
}

void EchoPrank::loudCheck(Ctx& c) {
  if (c.s.micEnvelope > MIC_LOUD_THRESHOLD) {
    if (!loudTracking_) {
      loudTracking_ = true;
      loudSince_    = c.now;
    } else if (elapsed(c.now, loudSince_) >= kLoudHoldMs &&
               (!hadLoud_ || elapsed(c.now, lastLoudAt_) >= kLoudRefrMs)) {
      hadLoud_   = true;
      lastLoudAt_ = c.now;
      c.r.audio.play(Sound::BlaBla);
      c.r.motion.gesture(Gesture::Yap);
      c.r.face.setExpression(Expression::Mocking, 150);
      c.r.face.lookAt(pu::ownerSide(c), 0, 200);
      mocking_ = true;
      mock_.set(c.now, kMockMs);
    }
  } else {
    loudTracking_ = false;
  }
}

bool EchoPrank::update(Ctx& c) {
  if (mocking_ && mock_.due(c.now)) {
    mocking_ = false;
    c.r.face.setExpression(Expression::Neutral, 400);
    c.r.face.lookAt(0, 0, 300);
  }
  switch (step_) {
    case Step::Armed:
      if (end_.due(c.now)) {
        step_ = Step::Finish;
        t_.set(c.now, 0);
        break;
      }
      if (clapNow(c)) {
        hadClap_     = true;
        lastClapAt_  = c.now;
        firstClapAt_ = c.now;
        claps_       = 1;
        step_ = Step::Counting;                // silently: see the note at the top
      } else {
        loudCheck(c);
      }
      break;
    case Step::Counting:
      if (clapNow(c)) {
        lastClapAt_ = c.now;
        if (claps_ < kMaxBeeps) ++claps_;
      }
      if (elapsed(c.now, firstClapAt_) >= kWindowMs || elapsed(c.now, lastClapAt_) >= kLastGapMs) {
        t_.set(c.now, kAnswerDelayMs);
        step_ = Step::Delay;
      }
      break;
    case Step::Delay:
      if (t_.due(c.now)) {
        toSend_ = claps_;
        c.r.motion.gesture(Gesture::EarsPerk);
        c.r.face.setExpression(Expression::Mocking, 150);
        c.r.face.lookAt(pu::ownerSide(c), 0, 200);
        t_.set(c.now, 0);
        step_ = Step::Answering;
      }
      break;
    case Step::Answering:
      if (t_.due(c.now)) {
        if (toSend_ > 0) {
          c.r.audio.play(Sound::Beep);
          --toSend_;
          t_.set(c.now, kBeepGapMs);
        } else {
          mocking_ = true;
          mock_.set(c.now, kMockMs);
          loudTracking_ = false;
          spike_ = false;
          prevEnv_ = c.s.micEnvelope;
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

void EchoPrank::abort(Ctx& c) {
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.lookAt(0, 0, 250);
  step_ = Step::Done;
}

}  // namespace troll
