#pragma once
// Troll Bot — declarations of every prank. One class per file in src/pranks/.
//
// Pure C++: no Arduino, no millis(), no esp_random(), no delay(). A prank only uses
// c.now, c.rng, Timer and the IRobot interfaces; config.h supplies the thresholds.
// Every prank is an explicit state machine (enum Step) driven from update() at 50 Hz:
// no blocking, no heap, no statics that leak between runs — start() resets everything.
//
// Build variants (config.h): a prank that cannot exist without the chassis (cat_mug, edge_peek,
// sneak) is compiled only with HAS_WHEELS. dodge and phone_vib exist in both variants and branch
// on HAS_WHEELS inside. Everything else is the same code on both robots.
#include <stdint.h>
#include "config.h"
#include "core/prank.h"

namespace troll {

// ---------------------------------------------------------------- shared helpers
namespace pu {

// A comedic pause is never cut shorter than this, even when the web panel is filming.
constexpr uint32_t kFilmBeatMs = 500;

// A comedic beat: full length normally, capped to 0.5 s in film mode.
inline uint32_t beat(const Ctx& c, uint32_t ms) {
  return (c.filmMode && ms > kFilmBeatMs) ? kFilmBeatMs : ms;
}
// A long span (arming time, chirp interval, wander length) with an explicit film-mode value.
inline uint32_t span(const Ctx& c, uint32_t normalMs, uint32_t filmMs) {
  return c.filmMode ? filmMs : normalMs;
}
inline uint32_t rangeMs(Ctx& c, uint32_t lo, uint32_t hi) {
  return (uint32_t)c.rng.range((int32_t)lo, (int32_t)hi);
}

// Scores are 0 (cannot run) or 0.5..2.0 scaled by mood.
inline float clampScore(float v) { return v < 0.5f ? 0.5f : (v > 2.0f ? 2.0f : v); }
inline float boredomBoost(const Mood& m, float k) { return 1.0f + k * m.boredom * 0.01f; }
inline float grudgeBoost(const Mood& m, float k) { return 1.0f + k * m.grudge * 0.01f; }
inline float fatiguePenalty(const Mood& m, float k) { return 1.0f - k * m.fatigue * 0.01f; }

// The generic preconditions. The brain checks them too; a prank still returns 0 itself.
inline bool basicOk(const Prank& p, const Ctx& c) {
  if (c.cfg.toxicity < p.minToxicity()) return false;
  if (p.needsWheels() && !c.cfg.wheelsEnabled) return false;
  if (p.needsOwner() && !c.ownerHere) return false;
  if (p.makesNoise() && c.quietHours && !c.filmMode) return false;
  return true;
}

inline bool anyTouch(const SensorSnapshot& s) { return s.touch[0] || s.touch[1] || s.touch[2]; }
inline bool frontCliff(const SensorSnapshot& s) { return s.cliff[0] || s.cliff[1]; }

// Owner physically close: radar distance under OWNER_NEAR_CM, or a hand/face right in front.
inline bool ownerClose(const SensorSnapshot& s, bool useTof) {
  if (s.radarOk && s.ownerPresent && s.ownerDistCm > 0 && s.ownerDistCm < OWNER_NEAR_CM) return true;
  return useTof && s.tofMm < TOF_HAND_MM;
}
// Owner within OWNER_FAR_CM by radar, or simply "here" when there is no radar.
inline bool ownerWithinFar(const Ctx& c) {
  if (c.s.radarOk) return c.s.ownerPresent && c.s.ownerDistCm <= OWNER_FAR_CM;
  return c.ownerHere;
}
// Pupil x toward the owner, -1..1. Heading grows clockwise, so a larger owner heading = right.
inline float ownerSide(const Ctx& c) {
  return clampf(wrapDeg(c.ownerHeading - c.s.heading) / 60.0f, -1.0f, 1.0f);
}
// Pupil x away from the owner (never 0, so "away" is visible even when the owner is centred).
inline float awaySide(const Ctx& c) { return ownerSide(c) >= 0 ? -0.8f : 0.8f; }

// Gesture completion with a timeout. A gesture gets 100 ms to register as busy first.
inline bool gestureDone(const Ctx& c, uint32_t issuedAt, uint32_t maxMs) {
  const uint32_t e = elapsed(c.now, issuedAt);
  return e >= maxMs || (e >= 100 && !c.r.motion.gestureBusy());
}

enum class Poll : uint8_t { Wait, Done, Failed };
// Maneuver progress with a timeout (cancelled on timeout). 60 ms grace so a stale state from
// the previous maneuver is never read; Idle with the motors quiet after 300 ms counts as done.
inline Poll pollManeuver(const Ctx& c, uint32_t issuedAt, uint32_t maxMs) {
  const uint32_t e = elapsed(c.now, issuedAt);
  if (e < 60) return Poll::Wait;
  const ManeuverState st = c.r.motion.maneuverState();
  if (st == ManeuverState::Done) return Poll::Done;
  if (st == ManeuverState::Failed) return Poll::Failed;
  if (st == ManeuverState::Idle && e >= 300 && !c.s.motorsBusy) return Poll::Done;
  if (e >= maxMs) {
    c.r.motion.cancelManeuver();
    return Poll::Failed;
  }
  return Poll::Wait;
}

}  // namespace pu

#if HAS_WHEELS
// ---------------------------------------------------------------- cat_mug
// Drive to the desk edge, follow it to the mug, look the owner in the eye, push.
class CatMugPrank final : public Prank {
 public:
  const char* name() const override { return "cat_mug"; }
  const char* title() const override { return "Кот и кружка"; }
  uint8_t  minToxicity() const override { return 2; }
  bool     needsWheels() const override { return true; }
  uint32_t cooldownMs() const override { return 40u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 30000; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t {
    GoToEdge, AlignEdge, FollowEdge, LookAtOwner, Beat, Windup, Glance, Swipe,
    Success, Retract, Retreat, Finish, Done
  };
  void enter(Ctx& c, Step s);
  void fail(Ctx& c);
  Step     step_   = Step::Done;
  uint32_t stepAt_ = 0;
  bool     failed_ = false;
  Timer    t_;
};
#endif  // HAS_WHEELS

// ---------------------------------------------------------------- smoke_det
// The dying-battery smoke alarm chirp, once every 1–3 minutes, face perfectly neutral.
class SmokeDetPrank final : public Prank {
 public:
  const char* name() const override { return "smoke_det"; }
  bool     background() const override { return true; }
  const char* title() const override { return "Датчик дыма"; }
  uint32_t cooldownMs() const override { return 60u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 26u * 60u * 1000u; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Waiting, Paused, Resuming, Done };
  void scheduleChirp(Ctx& c);
  void rebase(const Ctx& c);
  bool ownerNear(const Ctx& c, bool paused) const;
  void pause(Ctx& c);
  Step     step_ = Step::Done;
  Timer    end_, chirp_, resume_, rebase_;
  uint16_t chirps_ = 0;
  uint16_t baseCm_ = 0;          // radar distance the owner normally sits at, 0 = unknown
  bool     tofUsable_ = true;
};

// ---------------------------------------------------------------- near_rhythm
// A beep exactly every minute, ten times; the eleventh never comes... then one more.
class NearRhythmPrank final : public Prank {
 public:
  const char* name() const override { return "near_rhythm"; }
  bool     background() const override { return true; }
  const char* title() const override { return "Почти ритм"; }
  uint32_t cooldownMs() const override { return 60u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 13u * 60u * 1000u; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Beeping, Skip, Extra, Tail, Done };
  Step    step_ = Step::Done;
  Timer   t_;
  uint8_t beeps_ = 0;
};

// ---------------------------------------------------------------- phone_vib
// A phone on vibrate, on the desk. Two or three bursts, innocent face.
// Full: the wheels buzz (Wiggle). Lite: the head and the ears jitter over a low buzzer hum.
class PhoneVibPrank final : public Prank {
 public:
  const char* name() const override { return "phone_vib"; }
  const char* title() const override { return "Телефон жужжит"; }   // fits PrankStat::title[32] in UTF-8
  bool     needsWheels() const override { return HAS_WHEELS != 0; }
  uint32_t cooldownMs() const override { return 20u * 60u * 1000u; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Burst, Gap, Hold, Done };
  void startBurst(Ctx& c);
  void jitter(Ctx& c);
  Step    step_ = Step::Done;
  Timer   t_, jit_;
  uint8_t burst_ = 0, bursts_ = 0;
  bool    flip_ = false;
};

// ---------------------------------------------------------------- play_dead
// Screen off, servos limp, for up to 8 minutes. The owner leans in — scream.
class PlayDeadPrank final : public Prank {
 public:
  const char* name() const override { return "play_dead"; }
  const char* title() const override { return "Мёртвый"; }
  uint8_t  minToxicity() const override { return 2; }
  uint32_t cooldownMs() const override { return 60u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 9u * 60u * 1000u; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Dead, Scare, Laugh, Finish, Done };
  Step  step_ = Step::Done;
  Timer end_, settle_, t_;
  bool  tofArmed_ = false, touchWas_ = false;
};

#if HAS_WHEELS
// ---------------------------------------------------------------- edge_peek
// Nose over the edge of the desk, a long suspicious look at the owner, then back off, smug.
class EdgePeekPrank final : public Prank {
 public:
  const char* name() const override { return "edge_peek"; }
  const char* title() const override { return "На краю"; }
  bool     needsWheels() const override { return true; }
  bool     makesNoise() const override { return false; }
  uint32_t cooldownMs() const override { return 30u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 40000; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Peek, Stare, Retreat, Hold, Finish, Done };
  void stare(Ctx& c);
  void retreat(Ctx& c);
  Step     step_ = Step::Done;
  uint32_t stepAt_ = 0, overEdgeAt_ = 0;
  bool     overEdge_ = false, failed_ = false;
  Timer    t_, track_;
};
#endif  // HAS_WHEELS

// ---------------------------------------------------------------- stare
// Just stares. No blinking, no glances, 40–90 seconds. Then looks away and sighs.
class StarePrank final : public Prank {
 public:
  const char* name() const override { return "stare"; }
  const char* title() const override { return "Пялится"; }
  bool     makesNoise() const override { return false; }
  uint32_t cooldownMs() const override { return 20u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 2u * 60u * 1000u; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Staring, LookAway, Done };
  Step  step_ = Step::Done;
  Timer hold_, track_, t_;
};

// ---------------------------------------------------------------- dodge
// Armed for a few minutes: a hand comes for the robot — it jumps back and blows a raspberry.
// Full: a Dodge maneuver on the wheels. Lite: the head jerks away, ears back, same face and sound.
class DodgePrank final : public Prank {
 public:
  const char* name() const override { return "dodge"; }
  bool     background() const override { return true; }
  const char* title() const override { return "Уворачивается"; }
  bool     needsWheels() const override { return HAS_WHEELS != 0; }
  uint32_t cooldownMs() const override { return 30u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 330000; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Armed, Dodging, Recover, Refractory, Finish, Done };
  Step     step_ = Step::Done;
  uint32_t stepAt_ = 0;
  Timer    end_, sample_, t_;
  uint16_t prevTof_ = TOF_NONE_MM;
  bool     armed_ = false;
  uint8_t  dodges_ = 0;
};

// ---------------------------------------------------------------- echo
// Armed for 5 minutes: claps are answered with the same number of beeps, shouting with bla-bla.
class EchoPrank final : public Prank {
 public:
  const char* name() const override { return "echo"; }
  bool     background() const override { return true; }
  const char* title() const override { return "Эхо"; }
  uint32_t cooldownMs() const override { return 30u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 330000; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Armed, Counting, Delay, Answering, Finish, Done };
  bool clapNow(const Ctx& c);
  void loudCheck(Ctx& c);
  Step     step_ = Step::Done;
  Timer    end_, t_, mock_;
  uint32_t lastClapAt_ = 0, firstClapAt_ = 0, loudSince_ = 0, lastLoudAt_ = 0;
  bool     hadClap_ = false, hadLoud_ = false, loudTracking_ = false, mocking_ = false;
  uint8_t  claps_ = 0, toSend_ = 0;
  bool     spike_ = false;       // a loud burst is being watched: clap or shout?
  uint32_t spikeAt_ = 0;
  uint16_t prevEnv_ = 0;         // envelope one tick ago
};

// ---------------------------------------------------------------- mimic
// Armed for 5 minutes: whenever the owner talks, the jaw flaps and the robot goes bla-bla-bla.
class MimicPrank final : public Prank {
 public:
  const char* name() const override { return "mimic"; }
  bool     background() const override { return true; }
  const char* title() const override { return "Передразнивает"; }
  uint32_t cooldownMs() const override { return 30u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 330000; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Armed, Mocking, Cool, Finish, Done };
  Step     step_ = Step::Done;
  Timer    end_, yap_, t_;
  uint32_t silentAt_ = 0;
  uint32_t episodeAt_ = 0;       // when the current mocking episode began
  uint32_t quietAt_ = 0;         // last moment our own sound or jaw was running
  bool     silentTracking_ = false;
  uint8_t  episodes_ = 0;
};

// ---------------------------------------------------------------- fake_notif
// A phone "ding" when the room is quiet and the owner sits still. Innocent face. Repeats.
class FakeNotifPrank final : public Prank {
 public:
  const char* name() const override { return "fake_notif"; }
  bool     background() const override { return true; }
  const char* title() const override { return "Уведомление"; }
  uint32_t cooldownMs() const override { return 45u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 630000; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Waiting, Ready, Ding, Done };
  Step     step_ = Step::Done;
  Timer    end_, next_, t_;
  uint32_t quietAt_ = 0;
  bool     quietTracking_ = false;
  uint8_t  count_ = 0, target_ = 0;
};

#if HAS_WHEELS
// ---------------------------------------------------------------- sneak
// Only while the owner is away: wanders a bit, then turns back to where the owner sits and
// freezes with the most innocent face it has. "Who, me? I have been here the whole time."
class SneakPrank final : public Prank {
 public:
  const char* name() const override { return "sneak"; }
  const char* title() const override { return "Переехал"; }
  uint8_t  minToxicity() const override { return 2; }
  bool     needsOwner() const override { return false; }
  bool     needsWheels() const override { return true; }
  bool     makesNoise() const override { return false; }
  uint32_t cooldownMs() const override { return 2u * 60u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 30u * 60u * 1000u; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { WaitAbsent, Wander, Turn, Done };
  void freeze(Ctx& c);
  Step     step_ = Step::Done;
  uint32_t absentAt_ = 0, stepAt_ = 0, wanderMaxMs_ = 0;
};
#endif  // HAS_WHEELS

// ---------------------------------------------------------------- no_off
// Only via the fake power button (brain forcePrank). Three presses, three stages of refusal.
class NoOffPrank final : public Prank {
 public:
  const char* name() const override { return "no_off"; }
  const char* title() const override { return "Не выключается"; }
  uint32_t cooldownMs() const override { return 0; }
  uint32_t reactionWindowMs() const override { return 60000; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { WaitPress, Dark, FakeOff, Payoff, Finish, Done };
  void stage2(Ctx& c);
  void stage3(Ctx& c);
  void payoff(Ctx& c);
  Step    step_ = Step::Done;
  Timer   t_, wait_;
  bool     prevBtn_ = false;
  uint8_t  presses_ = 0;
  uint32_t startedAt_ = 0;
};

// ---------------------------------------------------------------- clock
// False alarm. At a random moment the face turns into a huge countdown, 10..0, one tick per
// second, the Scheming squint on. Zero. Nothing happens. Innocent face. Works on both variants.
class ClockPrank final : public Prank {
 public:
  const char* name() const override { return "clock"; }
  const char* title() const override { return "Ложная тревога"; }
  uint32_t cooldownMs() const override { return 30u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 90000; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Wait, Glance, Count, Nothing, Innocent, Done };
  void showDigit(Ctx& c);
  Step    step_ = Step::Done;
  Timer   t_;
  int8_t  digit_ = 0;
};

// ---------------------------------------------------------------- whisper
// In a quiet room the robot mumbles at the edge of hearing (BlaBla at a tiny volume) and shuts
// up the moment the owner leans in or touches it. Three to five times. Both variants.
class WhisperPrank final : public Prank {
 public:
  const char* name() const override { return "whisper"; }
  const char* title() const override { return "Шепчет"; }
  bool     background() const override { return true; }
  uint32_t cooldownMs() const override { return 40u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 6u * 60u * 1000u; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Gap, Mumbling, Caught, Finish, Done };
  bool ownerComes(const Ctx& c) const;
  void hush(Ctx& c, bool caught);
  void restoreVolume(Ctx& c);
  Step     step_ = Step::Done;
  Timer    t_, end_;
  float    savedVolume_ = 0;
  bool     quiet_ = false;       // the speaker volume is lowered right now
  uint8_t  mumbles_ = 0, target_ = 0;
};

// ---------------------------------------------------------------- judge
// The owner has been talking for a while (on the phone, to somebody, to the robot). The head
// turns to them slowly, the Suspicious side-eye holds, then a long sigh and a look away.
class JudgePrank final : public Prank {
 public:
  const char* name() const override { return "judge"; }
  const char* title() const override { return "Осуждает"; }
  bool     background() const override { return true; }
  uint32_t cooldownMs() const override { return 30u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 6u * 60u * 1000u; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Listen, Turn, Hold, Sigh, Done };
  Step     step_ = Step::Done;
  Timer    t_, end_;
  uint32_t talkSince_ = 0, silentAt_ = 0;
  bool     talking_ = false;
};

// ---------------------------------------------------------------- gift (New Year pack)
// Only with Settings::packNewYear. Counts the days to New Year on the screen (real clock), and
// at a random moment plays Jingle with the Evil grin: no presents this year. Both variants.
class GiftPrank final : public Prank {
 public:
  const char* name() const override { return "gift"; }
  const char* title() const override { return "Без подарков"; }   // fits PrankStat::title[32] in UTF-8
  uint32_t cooldownMs() const override { return 30u * 60u * 1000u; }
  uint32_t reactionWindowMs() const override { return 3u * 60u * 1000u; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Countdown, Wait, Payoff, Finish, Done };
  bool showCountdown(Ctx& c);
  Step    step_ = Step::Done;
  Timer   t_;
  uint8_t payoffs_ = 0, target_ = 0;
};

}  // namespace troll
