// Troll Bot — smoke_det: the "battery dying" smoke-alarm chirp, once every 1–3 minutes for
// 10–25 minutes, with a perfectly neutral face. It shuts up while the owner is close enough
// to locate the sound and resumes 90 s after they sit back down.
// "Close" is relative: the robot lives on the desk, so a seated owner is always inside
// OWNER_NEAR_CM. The distance the owner sits at is the baseline; leaning in from it (or a
// hand in front of the ToF) pauses the chirps. An owner who stays "close" for two minutes
// has simply settled there, and that becomes the new baseline.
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
constexpr uint32_t kRebaseMs     = 120000;  // paused this long = the owner sits there now
constexpr uint32_t kFilmRebaseMs = 6000;
constexpr uint16_t kApproachCm   = 30;      // closer than the baseline by this = leaning in
constexpr uint16_t kReleaseCm    = 15;      // ...and back within this of it = sat back
}  // namespace

float SmokeDetPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  return pu::clampScore(0.8f * pu::boredomBoost(c.mood, 0.7f));
}

void SmokeDetPrank::scheduleChirp(Ctx& c) {
  chirp_.set(c.now, pu::span(c, pu::rangeMs(c, kChirpMinMs, kChirpMaxMs), kFilmChirpMs));
}

void SmokeDetPrank::rebase(const Ctx& c) {
  const bool radar = c.s.radarOk && c.s.ownerPresent && c.s.ownerDistCm > 0;
  baseCm_ = radar ? c.s.ownerDistCm : 0;
  // A mug parked in front of the ToF must not pause the prank forever: only trust the ToF
  // "hand near" signal when the view is clear now.
  tofUsable_ = c.s.tofMm >= TOF_HAND_MM;
}

bool SmokeDetPrank::ownerNear(const Ctx& c, bool paused) const {
  if (tofUsable_ && c.s.tofMm < TOF_HAND_MM) return true;
  if (!(c.s.radarOk && c.s.ownerPresent && c.s.ownerDistCm > 0)) return false;
  const uint32_t d = c.s.ownerDistCm;
  // No baseline, or the owner was well away from the desk: the absolute limit applies.
  if (baseCm_ == 0 || baseCm_ >= OWNER_NEAR_CM + kApproachCm) return d < OWNER_NEAR_CM;
  return d + (paused ? kReleaseCm : kApproachCm) <= baseCm_;
}

void SmokeDetPrank::pause(Ctx& c) {
  rebase_.set(c.now, pu::span(c, kRebaseMs, kFilmRebaseMs));
  step_ = Step::Paused;
}

void SmokeDetPrank::start(Ctx& c) {
  chirps_ = 0;
  rebase(c);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 300);
  c.r.face.setIdle(true);
  end_.set(c.now, pu::span(c, pu::rangeMs(c, kTotalMinMs, kTotalMaxMs), kFilmTotalMs));
  scheduleChirp(c);
  step_ = Step::Waiting;
  if (ownerNear(c, false)) pause(c);
}

bool SmokeDetPrank::update(Ctx& c) {
  if (step_ == Step::Done) return false;
  if (end_.due(c.now)) {
    step_ = Step::Done;
    return false;
  }
  const bool near = ownerNear(c, step_ == Step::Paused);
  switch (step_) {
    case Step::Waiting:
      if (near) {
        pause(c);
      } else if (chirp_.due(c.now)) {
        c.r.audio.play(Sound::SmokeDetector);
        ++chirps_;
        scheduleChirp(c);
      }
      break;
    case Step::Paused:
      if (near && rebase_.due(c.now)) {
        rebase(c);                     // they are not hunting for the sound, they sit here
      } else if (!near) {
        resume_.set(c.now, pu::span(c, kResumeMs, kFilmResumeMs));
        step_ = Step::Resuming;
      }
      break;
    case Step::Resuming:
      if (near) {
        pause(c);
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
