// Troll Bot — smoke_det: the "battery dying" smoke-alarm chirp, once every 1–3 minutes for
// 10–25 minutes, with a perfectly neutral face. It shuts up while the owner is close enough
// to locate the sound and resumes 90 s after they sit back down.
#include "pranks/pranks.h"

namespace troll {

namespace {
constexpr uint32_t kChirpMinMs   = 60000;
constexpr uint32_t kChirpMaxMs   = 180000;
constexpr uint32_t kFilmChirpMs  = 3000;
constexpr uint32_t kTotalMinMs   = 10u * 60u * 1000u;
constexpr uint32_t kTotalMaxMs   = 25u * 60u * 1000u;
constexpr uint32_t kFilmTotalMs  = 20000;
constexpr uint32_t kResumeMs     = 90000;
constexpr uint32_t kFilmResumeMs = 3000;
}  // namespace

float SmokeDetPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.8f * pu::boredomBoost(c.mood, 0.7f));
}

void SmokeDetPrank::scheduleChirp(Ctx& c) {
  chirp_.set(c.now, pu::span(c, pu::rangeMs(c, kChirpMinMs, kChirpMaxMs), kFilmChirpMs));
}

void SmokeDetPrank::start(Ctx& c) {
  chirps_ = 0;
  // A mug parked in front of the ToF must not pause the prank forever: only trust the ToF
  // "hand near" signal when the view was clear at the start.
  tofUsable_ = c.s.tofMm >= TOF_HAND_MM;
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.setIdle(true);
  end_.set(c.now, pu::span(c, pu::rangeMs(c, kTotalMinMs, kTotalMaxMs), kFilmTotalMs));
  scheduleChirp(c);
  step_ = pu::ownerClose(c.s, tofUsable_) ? Step::Paused : Step::Waiting;
}

bool SmokeDetPrank::update(Ctx& c) {
  if (step_ == Step::Done) return false;
  if (end_.due(c.now)) {
    step_ = Step::Done;
    return false;
  }
  const bool near = pu::ownerClose(c.s, tofUsable_);
  switch (step_) {
    case Step::Waiting:
      if (near) {
        step_ = Step::Paused;
      } else if (chirp_.due(c.now)) {
        c.r.audio.play(Sound::SmokeDetector);
        ++chirps_;
        scheduleChirp(c);
      }
      break;
    case Step::Paused:
      if (!near) {
        resume_.set(c.now, pu::span(c, kResumeMs, kFilmResumeMs));
        step_ = Step::Resuming;
      }
      break;
    case Step::Resuming:
      if (near) {
        step_ = Step::Paused;
      } else if (resume_.due(c.now)) {
        scheduleChirp(c);
        step_ = Step::Waiting;
      }
      break;
    case Step::Done:
      return false;
  }
  return true;
}

void SmokeDetPrank::abort(Ctx& c) {
  c.r.face.setExpression(Expression::Neutral, 250);
  step_ = Step::Done;
}

}  // namespace troll
