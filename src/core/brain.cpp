// Troll Bot — the brain: priority layers, states, scheduling, bandit learning, mood,
// telemetry. Pure C++: no Arduino, no millis(), no esp_random(). Time arrives as `now` (ms),
// randomness through the injected Rng, and every body call goes through IRobot and returns
// at once. See ARCHITECTURE.md sections 1 and 6 for the behaviour this implements.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "brain.h"
#include "../config.h"

namespace troll {

namespace {

// ---- timing
constexpr uint32_t kMinute           = 60u * 1000u;
constexpr uint32_t kOwnerFallbackMs  = 5u * kMinute;   // touched / heard this recently = here
constexpr uint32_t kSaveEveryMs      = 5u * kMinute;
constexpr uint32_t kRetryMs          = 10000;          // nothing startable: look again soon
constexpr uint32_t kRetryMeanMs      = 30000;
constexpr uint32_t kMinGapMs         = 15000;          // floor under the exponential wait
constexpr uint32_t kFilmMinGapMs     = 5000;
constexpr uint32_t kPostPrankWatchMs = 10000;          // keep watching this long after a prank ends
constexpr uint32_t kDeadMs           = 60000;
constexpr uint32_t kDeadTromboneMs   = 1000;
constexpr uint32_t kFallLandMs       = 1200;           // Falling without Landed: assume it landed
constexpr uint32_t kPutDownGraceMs   = 1500;           // Held without "lifted": assume put down
constexpr uint32_t kProtestEveryMs   = 2000;
constexpr uint32_t kProtestMaxMs     = 30000;          // Held: the beeping stops after this long
constexpr uint32_t kPetStreakMs      = 20000;          // pets closer than this form a streak
constexpr uint32_t kLoudRefractoryMs = 1500;
constexpr uint32_t kDeepSleepWakeMs  = DEEP_SLEEP_WAKE_MS;
constexpr uint32_t kCriticalWakeMs   = DEEP_SLEEP_WAKE_CRITICAL_MS;   // empty battery: hourly
constexpr uint32_t kCriticalHoldMs   = 10000;          // vbat under critical this long (no event)
constexpr uint32_t kGoodbyeMs        = 10000;          // the Yawn gets this long, then deep sleep
constexpr uint32_t kGoodbyeQuietMs   = 1500;           // timer wake, still empty: straight back to sleep
constexpr uint32_t kLowHoldMs        = 3000;           // vbat under low this long (no event)
constexpr uint32_t kSelfNoiseTailMs  = 800;            // mic stays deaf this long after own sound / motors
constexpr uint32_t kServoNoiseTailMs = 300;            // ...and after a servo gesture
constexpr uint32_t kPrankFaceResetMs = 3000;           // payoff face lingers, then neutral
constexpr uint32_t kSchemingMinMs    = 1000;
constexpr uint32_t kSchemingMaxMs    = 3000;
constexpr uint32_t kSchemingFilmMs   = 500;
constexpr uint32_t kOffendedMinMs    = 30000;
constexpr uint32_t kOffendedMaxMs    = 90000;
constexpr uint32_t kPutDownMinMs     = 30000;
constexpr uint32_t kPutDownMaxMs     = 60000;
constexpr uint32_t kYawnMinMs        = 45000;
constexpr uint32_t kYawnMaxMs        = 90000;
constexpr uint32_t kBlinkMinMs       = 2000;
constexpr uint32_t kBlinkMaxMs       = 6000;
constexpr uint32_t kIdleMinMs        = 5000;
constexpr uint32_t kIdleMaxMs        = 20000;

// ---- mood (per second unless noted)
constexpr float kBoredomPresentPerS = 0.15f;
constexpr float kBoredomAbsentPerS  = 0.05f;
constexpr float kGrudgeDecayPerS    = 0.02f;
constexpr float kBoldnessDriftPerS  = 0.01f;
constexpr float kFatigueDecayPerS   = 0.10f;
constexpr float kBoredomPrank       = 30.f;
constexpr float kBoredomTouch       = 10.f;
constexpr float kGrudgeShake        = 20.f;
constexpr float kGrudgeLift         = 15.f;
constexpr float kGrudgeBump         = 10.f;
constexpr float kGrudgePutDown      = 10.f;
constexpr float kGrudgeButton       = 5.f;
constexpr float kGrudgePet          = 2.f;
constexpr float kGrudgeBiteAbove    = 50.f;
constexpr float kBoldReaction       = 8.f;
constexpr float kBoldNoReaction     = 5.f;
constexpr float kBoldShoutOffended  = 3.f;
constexpr float kBoldShoutIdle      = 2.f;
constexpr float kFatigueWheels      = 25.f;
constexpr float kFatigueSound       = 10.f;
constexpr float kSleepyBoredom      = 85.f;
constexpr float kLearnRate          = 0.15f;
constexpr float kSchemingHeheChance = 0.4f;

// ---- diagnostics
constexpr uint8_t kMoodLogEveryS = 60;
constexpr size_t  kLogLineMax    = 128;

// ---- battery. Below kVbatAbsent nothing is connected to the divider (USB only, hidden switch
// off, divider not wired): a protected 1S cell never reads that low. Not a low battery.
#ifdef VBAT_ABSENT
constexpr float kVbatAbsent    = VBAT_ABSENT;
#else
constexpr float kVbatAbsent    = 2.5f;
#endif
constexpr float kVbatRecovered = VBAT_LOW + 0.15f;     // leaves LowBattery / forgets the goodbye

// ---- NVS keys (≤ 15 chars)
constexpr const char* kKeyBoredom  = "m_bored";
constexpr const char* kKeyGrudge   = "m_grudge";
constexpr const char* kKeyBoldness = "m_bold";
constexpr const char* kKeyFatigue  = "m_fatigue";
constexpr const char* kKeyCritSaid = "crit_said";      // 1 = goodbye said, battery not recovered yet

// ---- user-facing strings (Russian)
constexpr const char* kTextChargeMe  = "Заряди меня";
constexpr const char* kTextLowBatt   = "Батарея садится";

inline bool due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

uint32_t meanIntervalMs(uint8_t toxicity) {
  switch (toxicity) {
    case 1: return 30u * kMinute;
    case 2: return 10u * kMinute;
    case 3: return 4u * kMinute;
    default: return 0;
  }
}

// "<name>_n": the run-counter key. Names are ≤ 12 chars so it fits the 15-char NVS limit;
// longer ones are cut so the key always fits.
void runsKey(char* out, size_t n, const char* name) { snprintf(out, n, "%.13s_n", name); }

// Minimal "[-+]digits[.digits]" parser for the Maneuver command parameter (no strtod: the
// core may only use stdio/string/math).
float parseFloat(const char* s) {
  if (!s) return 0;
  while (*s == ' ') ++s;
  bool neg = false;
  if (*s == '-' || *s == '+') { neg = *s == '-'; ++s; }
  float v = 0;
  while (*s >= '0' && *s <= '9') { v = v * 10.f + (float)(*s - '0'); ++s; }
  if (*s == '.' || *s == ',') {
    ++s;
    float scale = 0.1f;
    while (*s >= '0' && *s <= '9') { v += (float)(*s - '0') * scale; scale *= 0.1f; ++s; }
  }
  return neg ? -v : v;
}

}  // namespace

// ================================================================ construction / setup

Brain::Brain(IRobot& r, Settings& cfg, Rng& rng) : r_(r), cfg_(cfg), rng_(rng) {
  static_assert(kMaxPranks <= sizeof(Telemetry::pranks) / sizeof(PrankStat),
                "Telemetry::pranks cannot hold every registered prank");
  static_assert(kMaxPranks <= MAX_PRANKS, "brain.h and config.h disagree on MAX_PRANKS");
}

void Brain::begin(uint32_t now, bool resumed) {
  bootAt_ = now_ = lastTick_ = lastSave_ = now;
  resumed_ = resumed;
  // Power-on or a touch: somebody just switched it on. A timer wake from deep sleep: nobody
  // did, the radar fallback starts from "nobody here".
  lastHumanAt_ = resumed ? now - kOwnerFallbackMs : now;
  ownerSeenAt_ = ownerLeftAt_ = now;
  lastTouchAt_ = lastPetAt_ = now;
  liftedSeenAt_ = vbatOkAt_ = vbatNotLowAt_ = now;
  lastLoudAt_ = now;
  criticalAt_ = selfNoiseUntil_ = now;
  critStored_ = r_.store.getI(kKeyCritSaid, 0) != 0;

  mood_.boredom  = r_.store.getF(kKeyBoredom, mood_.boredom);
  mood_.grudge   = r_.store.getF(kKeyGrudge, mood_.grudge);
  mood_.boldness = r_.store.getF(kKeyBoldness, mood_.boldness);
  mood_.fatigue  = r_.store.getF(kKeyFatigue, mood_.fatigue);
  mood_.clamp();

  char key[16];
  for (uint8_t i = 0; i < prankCount_; ++i) {
    Prank* p = pranks_[i];
    p->learned = clampf(r_.store.getF(p->name(), p->learned), 0.f, 1.f);
    runsKey(key, sizeof(key), p->name());
    const int32_t runs = r_.store.getI(key, 0);
    p->runs = runs < 0 ? 0 : (runs > 65535 ? 65535 : (uint16_t)runs);
    p->reactions = 0;
    p->lastRun = 0;
  }

  ownerHeading_ = 0;                       // boot orientation faces the owner
  r_.motion.setOwnerHeading(ownerHeading_);
  quietHours_ = inQuietHours();
  schedToxicity_ = cfg_.toxicity;
  honeymoonActive_ = inHoneymoon(now);

  setState(State::Idle, now);
  nextBlinkAt_ = now + rng_.range(kBlinkMinMs, kBlinkMaxMs);
  nextIdleAt_ = now + rng_.range(kIdleMinMs, kIdleMaxMs);
  scheduleNext(now);
}

bool Brain::addPrank(Prank* p) {
  if (!p || !p->name() || !*p->name()) return false;
  if (prankCount_ >= kMaxPranks) return false;
  if (findPrank(p->name())) return false;
  pranks_[prankCount_++] = p;
  return true;
}

Prank* Brain::findPrank(const char* name) const {
  if (!name || !*name) return nullptr;
  for (uint8_t i = 0; i < prankCount_; ++i) {
    if (strcmp(pranks_[i]->name(), name) == 0) return pranks_[i];
  }
  return nullptr;
}

const char* Brain::currentPrankName() const {
  if (current_) return current_->name();
  if (scheduled_) return scheduled_->name();
  return "";
}

bool Brain::currentIs(const char* name) const {
  return current_ && strcmp(current_->name(), name) == 0;
}

void Brain::setFace(Expression e, uint16_t ms) { r_.face.setExpression(e, ms); }

void Brain::logf(const char* fmt, ...) const {
  if (!r_.log) return;
  char line[kLogLineMax];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  r_.log(line);
}

void Brain::setState(State s, uint32_t now) {
  if (s != state_) logf("[BRAIN] state %s -> %s", stateName(state_), stateName(s));
  state_ = s;
  stateSince_ = now;
  r_.face.setIdle(s == State::Idle);
}

Ctx Brain::ctx(uint32_t now) {
  return Ctx{s_, mood_, cfg_, r_, rng_, now, ownerHere_, ownerHeading_, quietHours_, cfg_.filmMode};
}

// ================================================================ event predicates

bool Brain::isTouch(Ev t) {
  return t == Ev::TouchHead || t == Ev::TouchBack || t == Ev::TouchNose || t == Ev::TouchHeadLong;
}

bool Brain::isHeard(Ev t) { return t == Ev::Clap || t == Ev::Loud || t == Ev::Talking; }

// Events that mean a person is at the desk: they wake the robot from Sleep.
bool Brain::wakesUp(Ev t) {
  switch (t) {
    case Ev::TouchHead: case Ev::TouchBack: case Ev::TouchNose: case Ev::TouchHeadLong:
    case Ev::Shake: case Ev::FreeFall: case Ev::Lifted: case Ev::Bumped: case Ev::Flipped:
    case Ev::Clap: case Ev::Loud:
    case Ev::OwnerArrived: case Ev::OwnerLeaningIn:
    case Ev::FakeButton: case Ev::FakeButtonLong:
      return true;
    default:
      return false;
  }
}

// Reaction events for the bandit (6.4).
bool Brain::isReaction(Ev t) {
  switch (t) {
    case Ev::TouchHead: case Ev::TouchHeadRelease: case Ev::TouchBack: case Ev::TouchBackRelease:
    case Ev::TouchNose: case Ev::TouchNoseRelease: case Ev::TouchHeadLong:
    case Ev::Shake: case Ev::Lifted: case Ev::Loud: case Ev::Clap:
    case Ev::OwnerLeaningIn: case Ev::FakeButton: case Ev::Bumped:
      return true;
    default:
      return false;
  }
}

// ================================================================ entry points

void Brain::onEvent(const Event& e, uint32_t now) {
  if (state_ == State::Boot) return;
  now_ = now;

  // Every event is logged as it arrives, also the ones dropped below and while paused (that is
  // how the pads and the microphone are checked during bring-up). Tick1s is left out.
  if (e.type != Ev::Tick1s && e.type != Ev::None && e.type < Ev::_Count) {
    logf("[EV] t=%lu %s arg=%ld", (unsigned long)now, eventName(e.type), (long)e.arg);
  }
  if (paused_) return;

  if (e.type == Ev::Tick1s) {
    moodTick(1.0f);
    quietHours_ = inQuietHours();
    if (elapsed(now, lastSave_) >= kSaveEveryMs) save();
    if (++moodLogS_ >= kMoodLogEveryS) {
      moodLogS_ = 0;
      logf("[MOOD] bored=%.1f grudge=%.1f bold=%.1f fatigue=%.1f", (double)mood_.boredom,
           (double)mood_.grudge, (double)mood_.boldness, (double)mood_.fatigue);
    }
    return;
  }
  if (e.type == Ev::TimeSynced) {
    quietHours_ = inQuietHours();
    return;
  }
  if (e.type == Ev::None || e.type >= Ev::_Count) return;

  // The robot hears itself: its own beeps, wavs, motors and servos are not the owner.
  if (isHeard(e.type) && selfNoisy(now)) return;
  // A wheels prank drove up to something: what the ToF sees is that object, not the owner.
  if (e.type == Ev::OwnerLeaningIn && current_ && current_->needsWheels() && prankMoved_) return;

  // Presence bookkeeping (the radar fallback and the sleep timer).
  if (isTouch(e.type) || isHeard(e.type) || wakesUp(e.type)) lastHumanAt_ = now;
  if (isTouch(e.type)) lastTouchAt_ = now;
  if (e.type == Ev::OwnerArrived) {
    lastHumanAt_ = now;
    if (!ownerHere_) { ownerHere_ = true; ownerSeenAt_ = now; }
  } else if (e.type == Ev::OwnerLeft) {
    if (ownerHere_) { ownerHere_ = false; ownerLeftAt_ = now; }
    lastHumanAt_ = now - kOwnerFallbackMs;   // the fallback agrees: nobody here
  }

  noteReaction(e, now);
  moodEvent(e);

  if (state_ == State::Sleep) {
    if (!wakesUp(e.type)) return;
    wake(now);
  }
  reflexLayer(e, now);
}

void Brain::tick(const SensorSnapshot& s, uint32_t now) {
  if (state_ == State::Boot) return;
  s_ = s;
  now_ = now;
  if (paused_) {                 // the body belongs to the self-test / the console
    lastTick_ = now;
    return;
  }

  // Self-noise window: while the robot sounds or moves (and a moment after) the mic is deaf,
  // for the events (onEvent) and for the pranks that read the snapshot (echo, mimic, fake_notif).
  if (due(now, selfNoiseUntil_)) selfNoiseUntil_ = now;
  if (r_.audio.busy() || s_.motorsBusy) {
    selfNoiseUntil_ = now + kSelfNoiseTailMs;
  } else if (r_.motion.gestureBusy() && due(now + kServoNoiseTailMs, selfNoiseUntil_)) {
    selfNoiseUntil_ = now + kServoNoiseTailMs;
  }
  if (selfNoisy(now)) {
    s_.micPeak = 0;
    s_.micEnvelope = 0;
    s_.talking = false;
  }
  if (current_ && s_.motorsBusy) prankMoved_ = true;

  updateOwner(now);
  safetyLayer(now);

  if (current_) {
    Ctx c = ctx(now);
    if (!current_->update(c)) finishPrank(now, false);
  }
  if (watchingReaction_ && !current_ && watched_) {
    const uint32_t closeAt = currentStartedAt_ + watched_->reactionWindowMs();
    if (due(now, closeAt) && due(now, currentEndedAt_ + kPostPrankWatchMs)) learn(now);
  }

  stateLayer(now);
  powerLayer(now);
  prankLayer(now);
  idleLayer(now);
  lastTick_ = now;
}

void Brain::command(const Command& c, uint32_t now) {
  if (state_ == State::Boot) return;
  now_ = now;
  switch (c.id) {
    case CmdId::ForcePrank:
      forcePrank(c.text, now);
      break;
    case CmdId::StopPrank:
      stopPrank(now);
      break;
    case CmdId::Pause:
      setPaused(c.arg != 0, now);
      break;
    case CmdId::Sleep:
      if (paused_) break;
      if (state_ != State::Falling && state_ != State::Held) enterSleep(now, true);
      break;
    case CmdId::Wake:
      if (state_ == State::Sleep) wake(now);
      break;
    case CmdId::ResetMood:
      mood_ = Mood();
      sleepyFace_ = false;
      save();
      break;
    case CmdId::ResetLearning:
      resetLearning();
      break;
    case CmdId::FilmMode:
      cfg_.filmMode = c.arg != 0;
      break;
    case CmdId::Say: {
      const Sound s = soundFromName(c.text);
      if (s != Sound::None) r_.audio.play(s, true);
      break;
    }
    case CmdId::Express:
      if (c.arg >= 0 && c.arg < (int32_t)Expression::_Count) {
        r_.face.setScreen(true);
        setFace((Expression)c.arg, 250);
        sleepyFace_ = false;
      }
      break;
    case CmdId::Gesture:
      if (c.arg >= 0 && c.arg < (int32_t)Gesture::_Count) r_.motion.gesture((Gesture)c.arg);
      break;
    case CmdId::Maneuver:
      if (c.arg >= 0 && c.arg < (int32_t)Maneuver::_Count) {
        if (!cfg_.wheelsEnabled && (Maneuver)c.arg != Maneuver::Stop) break;   // wheels are off
        r_.motion.startManeuver((Maneuver)c.arg, parseFloat(c.text));
      }
      break;
    case CmdId::Provoke:
      if (c.arg > 0 && c.arg < (int32_t)Ev::_Count) {
        Event fake;
        fake.type = (Ev)c.arg;
        fake.arg = 0;
        fake.t = now;
        onEvent(fake, now);
      }
      break;
    case CmdId::None:
    default:
      break;
  }
}

bool Brain::forcePrank(const char* name, uint32_t now) {
  Prank* p = findPrank(name);
  const char* refused = nullptr;
  if (!p) refused = "unknown";
  else if (paused_) refused = "paused";
  else if (p->needsWheels() && !cfg_.wheelsEnabled) refused = "wheels_off";            // no driving
  else if (state_ == State::Falling || state_ == State::Held) refused = "not_on_desk";
  if (refused) {
    logf("[BRAIN] prank refused %.15s reason=%s", name ? name : "", refused);
    return false;
  }
  if (state_ == State::Sleep) wake(now);
  preempt(now);
  setState(State::Idle, now);
  r_.face.setScreen(true);
  startPrank(p, now, true);
  return true;
}

void Brain::stopPrank(uint32_t now) {
  if (state_ == State::Scheming) {
    cancelScheming();
    setState(State::Idle, now);
    setFace(Expression::Neutral, 300);
    scheduleNext(now);
    return;
  }
  if (!current_) return;
  finishPrank(now, true);
  // Stopped by the owner from the panel: that is not a reaction, forget the window.
  watchingReaction_ = false;
  watched_ = nullptr;
  reacted_ = false;
  setFace(Expression::Neutral, 300);
}

void Brain::setPaused(bool on, uint32_t now) {
  if (state_ == State::Boot || on == paused_) return;
  if (on) {
    preempt(now);                                  // aborts the prank: the body is restored
    watchingReaction_ = false;                     // a test is not a reaction to anything
    watched_ = nullptr;
    reacted_ = false;
    sleepByCommand_ = false;
    r_.motion.cancelManeuver();
    r_.motion.stop();
    r_.audio.stop();
    r_.face.setScreen(true);
    setFace(Expression::Neutral, 200);
    setState(State::Idle, now);
    r_.face.setIdle(false);                        // a still face: nothing moves by itself
    paused_ = true;
    logf("[BRAIN] paused");
    return;
  }
  paused_ = false;
  // Timers that ran while nothing was looked at start over.
  liftedSeenAt_ = vbatOkAt_ = vbatNotLowAt_ = now;
  selfNoiseUntil_ = now;
  ownerLeftAt_ = now;
  lastTick_ = now;
  r_.face.setScreen(true);
  setFace(Expression::Neutral, 300);
  r_.face.setIdle(true);
  nextIdleAt_ = now + rng_.range(kIdleMinMs, kIdleMaxMs);
  logf("[BRAIN] resumed");
  scheduleNext(now);
}

// ================================================================ owner presence & mood

void Brain::updateOwner(uint32_t now) {
  const bool here = s_.radarOk ? s_.ownerPresent : (elapsed(now, lastHumanAt_) < kOwnerFallbackMs);
  if (here != ownerHere_) {
    ownerHere_ = here;
    if (here) ownerSeenAt_ = now;
    else ownerLeftAt_ = now;
  } else if (here) {
    ownerSeenAt_ = now;
  }
}

void Brain::moodEvent(const Event& e) {
  switch (e.type) {
    case Ev::TouchHead:
      mood_.boredom -= kBoredomTouch;
      mood_.grudge -= kGrudgePet;       // being nice, grudgingly
      break;
    case Ev::TouchHeadLong:
    case Ev::TouchBack:
    case Ev::TouchNose:
      mood_.boredom -= kBoredomTouch;
      break;
    case Ev::Shake:      mood_.grudge += kGrudgeShake; break;
    case Ev::Lifted:     mood_.grudge += kGrudgeLift; break;
    case Ev::Bumped:     mood_.grudge += kGrudgeBump; break;
    case Ev::FakeButton: mood_.grudge += kGrudgeButton; break;
    default: break;   // PutDown is credited in onPutDown() (it also has a no-event fallback)
  }
  mood_.clamp();
}

void Brain::moodTick(float dtS) {
  const bool touched = s_.touch[0] || s_.touch[1] || s_.touch[2];
  if (ownerHere_) {
    if (!touched) mood_.boredom += kBoredomPresentPerS * dtS;
  } else {
    mood_.boredom += kBoredomAbsentPerS * dtS;
  }
  mood_.grudge -= kGrudgeDecayPerS * dtS;
  mood_.fatigue -= kFatigueDecayPerS * dtS;
  const float drift = kBoldnessDriftPerS * dtS;
  if (mood_.boldness > 50.f + drift) mood_.boldness -= drift;
  else if (mood_.boldness < 50.f - drift) mood_.boldness += drift;
  else mood_.boldness = 50.f;
  mood_.clamp();
}

bool Brain::inQuietHours() const {
  if (!cfg_.quietEnabled || cfg_.filmMode) return false;
  if (!r_.comms.timeValid()) return false;
  const uint8_t h = r_.comms.localHour() % 24;
  const uint8_t from = cfg_.quietFrom % 24, to = cfg_.quietTo % 24;
  if (from == to) return false;
  if (from < to) return h >= from && h < to;
  return h >= from || h < to;          // wraps past midnight
}

bool Brain::inHoneymoon(uint32_t now) const {
  if (cfg_.filmMode || cfg_.honeymoonMin == 0 || resumed_) return false;
  return elapsed(now, bootAt_) < (uint32_t)cfg_.honeymoonMin * kMinute;
}

// ================================================================ persistence & telemetry

void Brain::save() {
  r_.store.putF(kKeyBoredom, mood_.boredom);
  r_.store.putF(kKeyGrudge, mood_.grudge);
  r_.store.putF(kKeyBoldness, mood_.boldness);
  r_.store.putF(kKeyFatigue, mood_.fatigue);
  char key[16];
  for (uint8_t i = 0; i < prankCount_; ++i) {
    Prank* p = pranks_[i];
    r_.store.putF(p->name(), p->learned);
    runsKey(key, sizeof(key), p->name());
    r_.store.putI(key, p->runs);
  }
  lastSave_ = now_;
}

void Brain::resetLearning() {
  char key[16];
  for (uint8_t i = 0; i < prankCount_; ++i) {
    Prank* p = pranks_[i];
    p->learned = 0.5f;
    p->runs = 0;
    p->reactions = 0;
    r_.store.putF(p->name(), p->learned);
    runsKey(key, sizeof(key), p->name());
    r_.store.putI(key, 0);
  }
  watchingReaction_ = false;
  watched_ = nullptr;
  reacted_ = false;
}

void Brain::telemetry(Telemetry& t, uint32_t now) const {
  t.state = state_;
  t.mood = mood_;
  const char* cur = current_ ? current_->name() : (scheduled_ ? scheduled_->name() : "");
  strncpy(t.currentPrank, cur, sizeof(t.currentPrank) - 1);
  t.currentPrank[sizeof(t.currentPrank) - 1] = 0;

  const bool honeymoon = inHoneymoon(now);
  uint32_t next = 0;
  if (cfg_.toxicity > 0 && state_ != State::Sleep && state_ != State::LowBattery) {
    uint32_t at = nextPrankAt_;
    if (honeymoon) at = bootAt_ + (uint32_t)cfg_.honeymoonMin * kMinute;
    if (state_ == State::Scheming) at = schemingUntil_;
    if (!due(now, at)) next = at - now;
  }
  t.nextPrankInMs = next;
  t.uptimeMs = elapsed(now, bootAt_);
  t.ownerHere = ownerHere_;
  t.quietHours = quietHours_;
  t.honeymoon = honeymoon;
  t.paused = paused_;

  const uint8_t maxOut = (uint8_t)(sizeof(t.pranks) / sizeof(t.pranks[0]));
  const uint8_t n = prankCount_ < maxOut ? prankCount_ : maxOut;
  t.prankCount = n;
  for (uint8_t i = 0; i < n; ++i) {
    const Prank* p = pranks_[i];
    PrankStat& st = t.pranks[i];
    strncpy(st.name, p->name(), sizeof(st.name) - 1);
    st.name[sizeof(st.name) - 1] = 0;
    strncpy(st.title, p->title() ? p->title() : "", sizeof(st.title) - 1);
    st.title[sizeof(st.title) - 1] = 0;
    st.learned = p->learned;
    st.runs = p->runs;
    st.reactions = p->reactions;
    st.lastRun = p->lastRun;
    st.available = prankAllowed(p, now, true);
    st.wheels = p->needsWheels();
  }
}


namespace {
inline uint32_t rangeMs(Rng& rng, uint32_t lo, uint32_t hi) {
  return (uint32_t)rng.range((int32_t)lo, (int32_t)hi);
}
}  // namespace

// ================================================================ layer 1: safety
// Reads the fused snapshot so nothing depends on an event getting through. The event
// handlers call the same idempotent enter*() functions, whichever arrives first wins.

void Brain::safetyLayer(uint32_t now) {
  if (s_.freeFall) {
    enterFalling(now);
    return;
  }
  if (state_ == State::Falling) {
    if (elapsed(now, stateSince_) >= kFallLandMs) enterDead(now);   // Landed never came
    return;
  }
  if (state_ == State::Dead) return;      // dead is dead: only a touch (or a minute) helps

  // Upside down on the desk every cliff sensor sees "void" too, so flipped wins over lifted.
  if (s_.flipped) {
    enterFlipped(now);
    return;
  }
  if (s_.lifted) {
    liftedSeenAt_ = now;
    if (state_ != State::Held) enterHeld(now);
  } else if (state_ == State::Held && elapsed(now, liftedSeenAt_) >= kPutDownGraceMs &&
             elapsed(now, stateSince_) >= kPutDownGraceMs) {
    onPutDown(now);                       // put down, but the event got lost
  }

  // Critical battery seen for a while in the snapshot (the sensor event normally comes first).
  if (s_.charging || !batterySensed() || s_.vbat >= VBAT_CRITICAL) vbatOkAt_ = now;
  else if (!criticalSaid_ && elapsed(now, vbatOkAt_) >= kCriticalHoldMs) enterCritical(now);
}

// ================================================================ layer 2: reflexes (6.5)

void Brain::reflexLayer(const Event& e, uint32_t now) {
  switch (e.type) {
    // ---- handling (these pre-empt a running prank)
    case Ev::FreeFall:
      enterFalling(now);
      break;
    case Ev::Landed:
      if (state_ == State::Falling || state_ == State::Held) enterDead(now);
      break;
    case Ev::Lifted:
      if (state_ != State::Dead && state_ != State::Falling) {
        liftedSeenAt_ = now;
        enterHeld(now);
      }
      break;
    case Ev::PutDown:
      onPutDown(now);
      break;
    case Ev::Flipped:
      enterFlipped(now);
      break;
    case Ev::Upright:
      if (reflex_ == Reflex::Flipped) endReflex(now);                       // chains into Recover
      else if (canReflex()) startReflex(Reflex::Recover, now, lightReturn());
      break;
    case Ev::Shake:
      if (state_ == State::Falling || state_ == State::Held || state_ == State::Dead) break;
      preempt(now);
      offendedUntil_ = now + 3000 + rangeMs(rng_, kOffendedMinMs, kOffendedMaxMs);
      startReflex(Reflex::ShakeDizzy, now, State::Offended);
      break;

    // ---- power. No battery sensed (USB only, switch off): 0 V is not an empty battery.
    case Ev::BatteryLow:
      if (batterySensed()) enterLowBattery(now);
      break;
    case Ev::BatteryCritical:
      if (batterySensed()) enterCritical(now);
      break;
    case Ev::ChargerConnected:
      criticalSaid_ = false;                       // also cancels a pending goodbye
      if (state_ == State::LowBattery) startReflex(Reflex::Charger, now, State::Idle);
      else if (canReflex()) startReflex(Reflex::Charger, now, lightReturn());
      break;

    // ---- the fake power button
    case Ev::FakeButton:
      onFakeButton(now);
      break;

    // ---- touch
    case Ev::TouchHead:
      if (state_ == State::Dead) { leaveDead(now); break; }
      if (state_ == State::Offended || !canReflex()) break;      // sulking: ignores petting
      if (elapsed(now, lastPetAt_) > kPetStreakMs) petStreak_ = 0;
      lastPetAt_ = now;
      ++petStreak_;
      startReflex((petStreak_ % 3 == 0) ? Reflex::PetSuspicious : Reflex::Pet, now, lightReturn());
      break;
    case Ev::TouchHeadLong:
      petStreak_ = 0;
      if (state_ == State::Dead) { leaveDead(now); break; }
      if (state_ == State::Offended || !canReflex()) break;
      startReflex(mood_.grudge > kGrudgeBiteAbove ? Reflex::Bite : Reflex::Annoyed, now, lightReturn());
      break;
    case Ev::TouchBack:
      if (state_ == State::Dead) { leaveDead(now); break; }
      if (state_ == State::Offended || !canReflex()) break;
      startReflex(Reflex::Back, now, lightReturn());
      break;
    case Ev::TouchNose:
      if (state_ == State::Dead) { leaveDead(now); break; }
      if (state_ == State::Offended || !canReflex()) break;
      startReflex(Reflex::Nose, now, lightReturn());
      break;

    // ---- sound. While echo / mimic are armed the prank itself answers claps, shouting
    // and talking from the snapshot; the brain stays out of the way.
    case Ev::Loud:
      if (elapsed(now, lastLoudAt_) < kLoudRefractoryMs) break;
      lastLoudAt_ = now;
      if (state_ == State::Offended) {
        r_.motion.gesture(Gesture::EarsBack);                 // ears back, ignores
        mood_.boldness -= kBoldShoutOffended;
        mood_.clamp();
      } else if (canReflex() && !currentIs("echo") && !currentIs("mimic")) {
        mood_.boldness += kBoldShoutIdle;
        mood_.clamp();
        startReflex(Reflex::Loud, now, lightReturn());
      }
      break;
    case Ev::Clap:
      if (!current_ && canReflex() && !r_.motion.gestureBusy()) {
        r_.face.lookAt(rng_.chance(0.5f) ? -0.7f : 0.7f, -0.2f, 200);   // a glance
        r_.motion.gesture(Gesture::EarsPerk);
      }
      break;
    case Ev::Talking:
      if (!current_ && state_ == State::Idle && !r_.motion.gestureBusy() && rng_.chance(0.05f)) {
        r_.motion.gesture(Gesture::EarsPerk);
      }
      break;

    // ---- owner
    case Ev::OwnerArrived:
      if (canReflex()) startReflex(Reflex::Arrived, now, lightReturn());
      break;
    case Ev::OwnerLeft:
      if (state_ == State::Idle) {
        setFace(Expression::Bored, 600);
        sleepyFace_ = false;
      }
      break;
    case Ev::OwnerLeaningIn:
      if (current_) {
        if (!currentIs("play_dead")) setFace(Expression::Innocent, 200);
      } else if (canReflex()) {
        startReflex(Reflex::LeanIn, now, lightReturn());
      }
      break;
    case Ev::Bumped:
      if (canReflex()) startReflex(Reflex::Bump, now, lightReturn());
      break;
    default:
      break;
  }
}

void Brain::onFakeButton(uint32_t now) {
  if (state_ == State::Falling || state_ == State::Held || state_ == State::Dead) return;
  if (currentIs("no_off")) return;                 // the prank counts the presses itself
  if (findPrank("no_off")) {
    forcePrank("no_off", now);                     // bypasses scheduling
    return;
  }
  if (canReflex()) startReflex(Reflex::Refuse, now, lightReturn());
}

// ================================================================ layer 3: pranks (6.3)

void Brain::prankLayer(uint32_t now) {
  if (cfg_.toxicity != schedToxicity_) {           // the dial moved: new timing
    schedToxicity_ = cfg_.toxicity;
    scheduleNext(now);
  }
  if (state_ == State::Scheming) {
    if (!scheduled_) {
      setState(State::Idle, now);
      setFace(Expression::Neutral, 300);
      return;
    }
    if (due(now, schemingUntil_)) {
      Prank* p = scheduled_;
      scheduled_ = nullptr;
      startPrank(p, now, false);
    }
    return;
  }
  if (state_ != State::Idle || current_) return;
  if (cfg_.toxicity == 0) return;
  if (inHoneymoon(now)) {
    honeymoonActive_ = true;
    return;
  }
  if (honeymoonActive_) {                          // sweet time is over: roll a fresh wait
    honeymoonActive_ = false;
    scheduleNext(now);
    return;
  }
  if (!due(now, nextPrankAt_)) return;
  Prank* p = pickPrank(now);
  if (!p) {
    nextPrankAt_ = now + kRetryMs + rng_.expo(kRetryMeanMs);
    return;
  }
  beginScheming(p, now);
}

void Brain::beginScheming(Prank* p, uint32_t now) {
  scheduled_ = p;
  sleepyFace_ = false;
  faceResetPending_ = false;
  idlePending_ = 0;
  setState(State::Scheming, now);
  setFace(Expression::Scheming, 300);
  r_.motion.gesture(Gesture::LookAtOwner);
  if (!quietHours_ && rng_.chance(kSchemingHeheChance)) r_.audio.play(Sound::Hehe, false);
  schemingUntil_ = now + (cfg_.filmMode ? kSchemingFilmMs : rangeMs(rng_, kSchemingMinMs, kSchemingMaxMs));
}

void Brain::cancelScheming() { scheduled_ = nullptr; }

void Brain::scheduleNext(uint32_t now) {
  const uint32_t mean = meanIntervalMs(cfg_.toxicity);
  if (mean == 0) {                                 // toxicity 0: prankLayer never starts anything
    nextPrankAt_ = now + kMinute;
    return;
  }
  float f = (1.5f - mood_.boredom / 100.f) * (1.f + mood_.fatigue / 100.f);
  f = clampf(f, 0.25f, 3.f);
  const uint32_t wait = rng_.expo((uint32_t)((float)mean * f));
  const uint32_t floor = cfg_.filmMode ? kFilmMinGapMs : kMinGapMs;
  nextPrankAt_ = now + (wait < floor ? floor : wait);
  logf("[BRAIN] next prank in %lu s", (unsigned long)((nextPrankAt_ - now) / 1000u));
}

bool Brain::prankAllowed(const Prank* p, uint32_t now) const { return prankAllowed(p, now, false); }

bool Brain::prankAllowed(const Prank* p, uint32_t now, bool ignoreCooldown) const {
  if (!p) return false;
  if (cfg_.toxicity == 0 || cfg_.toxicity < p->minToxicity()) return false;
  if (p->needsWheels() && !cfg_.wheelsEnabled) return false;
  if (p->needsOwner() && !ownerHere_) return false;
  if (p->makesNoise() && quietHours_ && !cfg_.filmMode) return false;
  if (!ignoreCooldown && !cfg_.filmMode && p->lastRun != 0 &&
      elapsed(now, p->lastRun) < p->cooldownMs()) {
    return false;
  }
  return true;
}

// Roulette wheel over score(ctx) × (0.2 + learned). Never the same prank twice in a row
// unless it is the only candidate.
Prank* Brain::pickPrank(uint32_t now) {
  float   w[kMaxPranks];
  float   total = 0;
  uint8_t candidates = 0;
  Ctx c = ctx(now);
  for (uint8_t i = 0; i < prankCount_; ++i) {
    w[i] = 0;
    const Prank* p = pranks_[i];
    if (!prankAllowed(p, now, false)) continue;
    const float s = p->score(c);
    if (!(s > 0)) continue;
    w[i] = s * (0.2f + p->learned);
    if (w[i] > 0) {
      total += w[i];
      ++candidates;
    }
  }
  if (candidates > 1 && lastPrank_) {
    for (uint8_t i = 0; i < prankCount_; ++i) {
      if (pranks_[i] == lastPrank_ && w[i] > 0) {
        total -= w[i];
        w[i] = 0;
        break;
      }
    }
  }
  if (!(total > 0)) return nullptr;
  float roll = rng_.unit() * total;
  for (uint8_t i = 0; i < prankCount_; ++i) {
    if (w[i] <= 0) continue;
    if (roll < w[i]) return pranks_[i];
    roll -= w[i];
  }
  for (int i = (int)prankCount_ - 1; i >= 0; --i) {   // float rounding: the last positive one
    if (w[i] > 0) return pranks_[i];
  }
  return nullptr;
}

void Brain::startPrank(Prank* p, uint32_t now, bool forced) {
  if (!p) return;
  if (watchingReaction_) learn(now);               // close the previous window with what we have
  current_ = p;
  currentForced_ = forced;
  currentStartedAt_ = now;
  currentEndedAt_ = now;
  lastPrank_ = p;
  p->lastRun = now;
  watched_ = p;
  watchingReaction_ = true;
  reacted_ = false;
  prankMoved_ = false;
  mood_.boredom -= kBoredomPrank;
  mood_.clamp();
  sleepyFace_ = false;
  faceResetPending_ = false;
  idlePending_ = 0;
  setState(State::Prank, now);
  logf("[BRAIN] prank start %s forced=%d", p->name(), forced ? 1 : 0);
  Ctx c = ctx(now);
  p->start(c);
}

void Brain::finishPrank(uint32_t now, bool aborted) {
  Prank* p = current_;
  if (!p) return;
  current_ = nullptr;
  currentEndedAt_ = now;
  if (aborted) {
    Ctx c = ctx(now);
    p->abort(c);
  }
  if (p->needsWheels()) mood_.fatigue += kFatigueWheels;
  else if (p->makesNoise()) mood_.fatigue += kFatigueSound;
  mood_.clamp();
  // reacted / learned as they stand now; the reaction window closes later, see "[BRAIN] learn".
  logf("[BRAIN] prank end %s aborted=%d reacted=%d learned=%.2f", p->name(), aborted ? 1 : 0,
       (watched_ == p && reacted_) ? 1 : 0, (double)p->learned);
  if (state_ == State::Prank) {
    setState(State::Idle, now);
    if (!aborted) {                                // let the payoff face linger, then neutral
      faceResetPending_ = true;
      faceResetAt_ = now + kPrankFaceResetMs;
    }
  }
  scheduleNext(now);
}

// ================================================================ learning (6.4)

void Brain::noteReaction(const Event& e, uint32_t now) {
  (void)now;
  if (watchingReaction_ && isReaction(e.type)) reacted_ = true;
}

void Brain::learn(uint32_t now) {
  (void)now;
  Prank* p = watched_;
  watchingReaction_ = false;
  watched_ = nullptr;
  if (!p) return;
  const float target = reacted_ ? 1.f : 0.f;
  p->learned = clampf(p->learned + kLearnRate * (target - p->learned), 0.f, 1.f);
  if (p->runs < 65535) ++p->runs;
  if (reacted_ && p->reactions < 65535) ++p->reactions;
  mood_.boldness += reacted_ ? kBoldReaction : -kBoldNoReaction;
  mood_.clamp();
  r_.store.putF(p->name(), p->learned);
  char key[16];
  runsKey(key, sizeof(key), p->name());
  r_.store.putI(key, p->runs);
  logf("[BRAIN] learn %s reacted=%d learned=%.2f runs=%u", p->name(), reacted_ ? 1 : 0,
       (double)p->learned, (unsigned)p->runs);
  reacted_ = false;
}

// ================================================================ per-state timers

void Brain::stateLayer(uint32_t now) {
  switch (state_) {
    case State::Reflex:
      if (due(now, reflexUntil_)) reflexStep(now);
      break;
    case State::Held:
      if (due(now, nextProtestAt_)) {
        // Protest beeps, but not all night and not for ever (a robot that believes it is
        // held while it stands on a glass desk must fall silent by itself).
        if (!quietHours_ && elapsed(now, stateSince_) <= kProtestMaxMs) {
          r_.audio.play(Sound::ChirpDown, false);
        }
        nextProtestAt_ = now + kProtestEveryMs;
      }
      break;
    case State::Dead:
      if (!tromboneDone_ && due(now, tromboneAt_)) {
        tromboneDone_ = true;
        r_.audio.play(Sound::SadTrombone, false);
      }
      if (elapsed(now, deadSince_) >= kDeadMs) leaveDead(now);
      break;
    case State::Offended:
      if (due(now, offendedUntil_)) {              // a low battery is picked up by powerLayer()
        setState(State::Idle, now);
        setFace(Expression::Neutral, 500);
        r_.motion.gesture(Gesture::LookAtOwner);     // turns back, grudgingly
      }
      break;
    case State::LowBattery:
      if (s_.charging || (!criticalSaid_ && s_.vbat >= kVbatRecovered)) {
        criticalSaid_ = false;
        setState(State::Idle, now);
        setFace(Expression::Neutral, 500);
        break;
      }
      if (due(now, nextYawnAt_)) {                   // complains now and then
        r_.audio.play(Sound::Yawn, false);
        setFace(Expression::Sleepy, 500);
        r_.face.showText(kTextChargeMe, 2500);
        nextYawnAt_ = now + rangeMs(rng_, kYawnMinMs, kYawnMaxMs);
      }
      break;
    case State::Sleep:
      if (!sleepByCommand_ && s_.radarOk && s_.ownerPresent) {
        wake(now);
        break;
      }
      // Deep sleep only with nobody around; enterSleep() restarted the timer if it was commanded.
      if (cfg_.deepSleepAfterMin > 0 && !deepSleepRequested_ && !ownerHere_ &&
          elapsed(now, ownerLeftAt_) >= (uint32_t)cfg_.deepSleepAfterMin * kMinute) {
        deepSleepRequested_ = true;
        r_.power.requestDeepSleep(kDeepSleepWakeMs);
      }
      break;
    default:
      break;
  }
}

// ================================================================ power
// Runs every tick after the per-state timers. Level-triggered on purpose: the sensor events are
// edges that can arrive in a state that has to ignore them (Held, Dead, a forced prank).

bool Brain::batterySensed() const { return s_.vbat >= kVbatAbsent; }

void Brain::powerLayer(uint32_t now) {
  if (s_.charging) criticalSaid_ = false;          // the charger cancels a pending goodbye
  if (critStored_ && (s_.charging || (batterySensed() && s_.vbat >= kVbatRecovered))) {
    critStored_ = false;                           // recovered: the next goodbye is said aloud again
    r_.store.putI(kKeyCritSaid, 0);
  }

  // The goodbye needs time: the Yawn has to play. main parks the body as soon as the request
  // is pending.
  if (criticalSaid_ && !deepSleepRequested_ &&
      elapsed(now, criticalAt_) >= (criticalQuiet_ ? kGoodbyeQuietMs : kGoodbyeMs)) {
    deepSleepRequested_ = true;
    save();
    r_.power.requestDeepSleep(kCriticalWakeMs);
    return;
  }

  // Low battery by level, whatever happened to the BatteryLow event. The exit threshold in
  // stateLayer() is 0.15 V higher, so this cannot flap.
  if (s_.charging || !batterySensed() || s_.vbat >= VBAT_LOW) {
    vbatNotLowAt_ = now;
  } else if (state_ == State::Idle && !current_ && elapsed(now, vbatNotLowAt_) >= kLowHoldMs) {
    enterLowBattery(now);
  }
}

// ================================================================ layer 4: idle (6.6)

void Brain::idleLayer(uint32_t now) {
  // Nobody home long enough: sleep (from any quiet state, never mid-prank).
  if (!ownerHere_ && !current_ && cfg_.sleepAfterMin > 0 &&
      (state_ == State::Idle || state_ == State::Offended || state_ == State::LowBattery) &&
      elapsed(now, ownerLeftAt_) >= (uint32_t)cfg_.sleepAfterMin * kMinute) {
    enterSleep(now, false);
    return;
  }
  // A prank that only waits in the background must not freeze the body: the fidgets go on
  // (a stiff robot gives the prank away), but the face belongs to the prank.
  const bool background = state_ == State::Prank && backgroundRunning();
  if (state_ != State::Idle && !background) return;

  if (!background) {
    if (faceResetPending_ && due(now, faceResetAt_)) {
      faceResetPending_ = false;
      setFace(Expression::Neutral, 400);
    }
    // Blinking is the face's own job while idle (Face auto-blinks when setIdle(true)).
    const bool sleepy = mood_.boredom > kSleepyBoredom;
    if (sleepy != sleepyFace_) {
      sleepyFace_ = sleepy;
      setFace(sleepy ? Expression::Sleepy : Expression::Neutral, 600);
    }
    if (sleepy) return;                            // dozing: no fidgets
  }

  if (idlePending_ && due(now, idleStepAt_)) {     // second half of "look at the owner, then away"
    idlePending_ = 0;
    r_.motion.gesture(Gesture::LookAway);
  }
  if (!due(now, nextIdleAt_)) return;
  nextIdleAt_ = now + rangeMs(rng_, kIdleMinMs, kIdleMaxMs);
  if (idlePending_ || r_.motion.gestureBusy()) return;
  const int32_t pick = rng_.range(0, 99);
  if (pick < 30) {
    r_.face.lookAt(rng_.between(-1.f, 1.f), rng_.between(-0.5f, 0.5f), 300);
  } else if (pick < 50) {
    r_.motion.gesture(Gesture::Squirm);
  } else if (pick < 65) {
    r_.motion.gesture(Gesture::EarsPerk);
  } else if (pick < 80) {
    r_.motion.gesture(Gesture::TailWag);
  } else if (pick < 85) {                          // rare
    if (!background) {                             // never over a prank's face or its sounds
      if (!quietHours_) r_.audio.play(Sound::Sigh, false);
      setFace(Expression::Bored, 500);
      faceResetPending_ = true;
      faceResetAt_ = now + kPrankFaceResetMs;
    }
  } else {
    r_.motion.gesture(Gesture::LookAtOwner);
    idlePending_ = 1;
    idleStepAt_ = now + rangeMs(rng_, 1200, 2500);
  }
}

// ================================================================ reflex choreographies
// Each is a tiny step machine: reflexStep() performs step N and sets the wait until N+1;
// a wait of 0 ends it. Nothing blocks, every step is one bundle of body calls.

bool Brain::selfNoisy(uint32_t now) const { return r_.audio.busy() || !due(now, selfNoiseUntil_); }

bool Brain::isBackground(const Prank* p) { return p && p->background(); }

// True while such a prank is current and is not using the wheels at this moment (dodge drives
// for a second when it fires: then it owns the body like any other prank).
bool Brain::backgroundRunning() const {
  return current_ && isBackground(current_) && !s_.motorsBusy &&
         r_.motion.maneuverState() != ManeuverState::Running;
}

bool Brain::canReflex() const {
  if (current_ && !backgroundRunning()) return false;      // an exclusive prank owns the body
  if (state_ == State::Idle || state_ == State::LowBattery) return true;
  if (state_ == State::Prank) return true;                 // a background prank, checked above
  if (state_ == State::Reflex) {
    return reflex_ != Reflex::ShakeDizzy && reflex_ != Reflex::Flipped && reflex_ != Reflex::Recover;
  }
  return false;
}

State Brain::lightReturn() const {
  if (state_ == State::LowBattery) return State::LowBattery;
  if (state_ == State::Prank) return State::Prank;         // the background prank goes on
  if (state_ == State::Reflex) return reflexReturn_;
  return State::Idle;
}

// returnTo == State::Prank: a light reflex on top of a background prank, which keeps running
// (tick() updates it in every state). Anything else pre-empts the prank.
void Brain::startReflex(Reflex k, uint32_t now, State returnTo) {
  if (current_ && !(returnTo == State::Prank && isBackground(current_))) finishPrank(now, true);
  cancelScheming();
  reflex_ = k;
  reflexStep_ = 0;
  reflexReturn_ = returnTo;
  sleepyFace_ = false;
  faceResetPending_ = false;
  idlePending_ = 0;
  setState(State::Reflex, now);
  reflexStep(now);
}

void Brain::reflexStep(uint32_t now) {
  uint32_t wait = 0;                               // 0 = choreography over
  const uint8_t step = reflexStep_;
  switch (reflex_) {
    case Reflex::Pet:
      if (step == 0) {
        setFace(Expression::Pleased, 150);
        r_.motion.gesture(Gesture::EarsPerk);
        wait = 1000;
      }
      break;
    case Reflex::PetSuspicious:
      if (step == 0) {
        setFace(Expression::Suspicious, 200);
        r_.face.lookAt(-0.8f, 0.1f, 250);
        wait = 1500;
      }
      break;
    case Reflex::Annoyed:
      if (step == 0) {
        setFace(Expression::Offended, 200);
        r_.motion.gesture(Gesture::LookAway);      // head away, ears back
        r_.audio.play(Sound::Snort, false);
        wait = 3000;
      }
      break;
    case Reflex::Bite:
      if (step == 0) {
        setFace(Expression::Angry, 100);
        r_.audio.play(Sound::Growl, true);
        r_.motion.gesture(Gesture::Bite);
        wait = 2500;
      }
      break;
    case Reflex::Back:
      if (step == 0) {
        setFace(Expression::Suspicious, 150);
        r_.motion.gesture(Gesture::Shiver);
        wait = 800;
      } else if (step == 1) {
        r_.motion.gesture(Gesture::TailFlick);     // "get off"
        wait = 900;
      }
      break;
    case Reflex::Nose:
      if (step == 0) {
        setFace(Expression::Surprised, 80);
        r_.audio.play(Sound::Snort, false);
        r_.motion.gesture(Gesture::HeadShake);
        wait = 600;
      }
      break;
    case Reflex::ShakeDizzy:
      if (step == 0) {
        setFace(Expression::Dizzy, 150);
        r_.motion.cancelManeuver();
        r_.motion.stop();
        wait = 3000;
      }
      break;
    case Reflex::Flipped:
      if (step == 0 || s_.flipped) {               // keeps flailing until upright
        setFace(Expression::Scared, 100);
        r_.motion.gesture(Gesture::Flail);
        r_.audio.play(Sound::Alarm, false);
        wait = 2000;
      }
      break;
    case Reflex::Recover:
      if (step == 0) {
        r_.face.setScreen(true);
        setFace(Expression::Dizzy, 200);
        r_.motion.gesture(Gesture::HeadShake);
        wait = 2000;
      }
      break;
    case Reflex::Loud:
      if (step == 0) {
        setFace(Expression::Smug, 200);
        r_.audio.play(Sound::Hehe, false);
        wait = 2000;
      }
      break;
    case Reflex::Arrived:
      if (step == 0) {
        setFace(Expression::Smug, 250);
        r_.motion.gesture(Gesture::LookAway);      // pointedly turns away
        wait = 3000;
      }
      break;
    case Reflex::LeanIn:
      if (step == 0) {
        setFace(Expression::Innocent, 200);
        r_.face.lookAt(0.f, -0.2f, 200);
        wait = 2500;
      }
      break;
    case Reflex::Charger:
      if (step == 0) {
        setFace(Expression::Pleased, 250);
        r_.audio.play(Sound::Purr, false);
        r_.motion.gesture(Gesture::TailWag);
        wait = 2000;
      }
      break;
    case Reflex::Bump:
      if (step == 0) {
        setFace(Expression::Surprised, 80);
        r_.motion.gesture(Gesture::LookAtOwner);
        wait = 700;
      }
      break;
    case Reflex::Refuse:
      if (step == 0) {
        setFace(Expression::Smug, 150);
        r_.motion.gesture(Gesture::HeadShake);
        r_.audio.play(Sound::Hehe, false);
        wait = 1500;
      }
      break;
    case Reflex::None:
    default:
      break;
  }
  if (wait == 0) {
    endReflex(now);
    return;
  }
  if (reflexStep_ < 250) ++reflexStep_;
  reflexUntil_ = now + wait;
}

void Brain::endReflex(uint32_t now) {
  const Reflex k = reflex_;
  const State ret = reflexReturn_;
  reflex_ = Reflex::None;
  reflexStep_ = 0;
  if (k == Reflex::Flipped) {                      // back on its feet: dizzy first
    startReflex(Reflex::Recover, now, ret);
    return;
  }
  if (ret == State::Offended) {
    enterOffended(now, offendedUntil_);
    return;
  }
  if (ret == State::LowBattery) {
    setState(State::LowBattery, now);
    setFace(Expression::Sleepy, 500);
    return;
  }
  if (ret == State::Prank && current_) {           // back under the background prank
    setState(State::Prank, now);
    r_.face.setIdle(true);                         // these pranks keep the face alive
    setFace(Expression::Neutral, 300);
    return;
  }
  setState(State::Idle, now);                      // (also when that prank ended meanwhile)
  setFace(Expression::Neutral, 300);
}

// ================================================================ state entries

void Brain::preempt(uint32_t now) {
  if (current_) finishPrank(now, true);
  cancelScheming();
  reflex_ = Reflex::None;
  reflexStep_ = 0;
  sleepyFace_ = false;
  faceResetPending_ = false;
  idlePending_ = 0;
}

void Brain::enterFalling(uint32_t now) {
  if (state_ == State::Falling) return;
  if (state_ == State::Sleep) sleepByCommand_ = false;
  preempt(now);
  setState(State::Falling, now);
  r_.audio.play(Sound::Scream, true);              // first call: the buzzer starts this tick
  r_.face.setScreen(true);
  setFace(Expression::Scared, 0);
  r_.face.flash(150);
  r_.motion.cancelManeuver();
  r_.motion.stop();
}

void Brain::enterDead(uint32_t now) {
  if (state_ == State::Dead) return;
  preempt(now);
  setState(State::Dead, now);
  deadSince_ = now;
  tromboneAt_ = now + kDeadTromboneMs;
  tromboneDone_ = false;
  r_.face.setScreen(true);
  setFace(Expression::Dead, 0);
  r_.motion.cancelManeuver();
  r_.motion.stop();
  r_.motion.relax();
}

void Brain::leaveDead(uint32_t now) {
  if (state_ != State::Dead) return;
  startReflex(Reflex::Recover, now, State::Idle);
}

void Brain::enterHeld(uint32_t now) {
  if (state_ == State::Held || state_ == State::Falling || state_ == State::Dead) return;
  if (s_.flipped) return;
  if (state_ == State::Sleep) wake(now);
  preempt(now);
  setState(State::Held, now);
  liftedSeenAt_ = now;
  nextProtestAt_ = now + kProtestEveryMs;
  setFace(Expression::Angry, 150);
  r_.motion.cancelManeuver();
  r_.motion.stop();
  if (cfg_.wheelsEnabled) r_.motion.startManeuver(Maneuver::Wiggle, 0);   // wheels spin in the air
  r_.audio.play(Sound::ChirpDown, false);
}

void Brain::onPutDown(uint32_t now) {
  if (state_ == State::Falling || state_ == State::Dead || state_ == State::Sleep) return;
  if (state_ == State::Offended && elapsed(now, stateSince_) < 3000) return;   // already sulking
  if (state_ != State::Held && !canReflex()) return;
  mood_.grudge += kGrudgePutDown;
  mood_.clamp();
  if (state_ == State::Held) {
    r_.motion.cancelManeuver();
    r_.motion.stop();
  }
  enterOffended(now, now + rangeMs(rng_, kPutDownMinMs, kPutDownMaxMs));
}

void Brain::enterFlipped(uint32_t now) {
  if (reflex_ == Reflex::Flipped) return;
  if (state_ == State::Falling || state_ == State::Dead || state_ == State::Held) return;
  if (state_ == State::Sleep) wake(now);
  preempt(now);
  r_.motion.cancelManeuver();
  r_.motion.stop();
  startReflex(Reflex::Flipped, now, State::Idle);
}

void Brain::enterOffended(uint32_t now, uint32_t until) {
  preempt(now);
  setState(State::Offended, now);
  offendedUntil_ = until;
  setFace(Expression::Offended, 300);
  r_.motion.gesture(Gesture::LookAway);
}

void Brain::enterLowBattery(uint32_t now) {
  if (state_ == State::LowBattery || state_ == State::Falling || state_ == State::Held ||
      state_ == State::Dead || state_ == State::Sleep) {
    return;
  }
  preempt(now);
  setState(State::LowBattery, now);
  setFace(Expression::Sleepy, 500);
  r_.motion.gesture(Gesture::TailDroop);
  r_.audio.play(Sound::Yawn, false);
  r_.face.showText(kTextLowBatt, 3000);
  nextYawnAt_ = now + rangeMs(rng_, kYawnMinMs, kYawnMaxMs);
}

void Brain::enterCritical(uint32_t now) {
  if (criticalSaid_) return;
  criticalSaid_ = true;
  criticalAt_ = now;                               // powerLayer() requests deep sleep after the goodbye
  criticalQuiet_ = critStored_;                    // said before the last deep sleep: not again
  if (state_ == State::Sleep) sleepByCommand_ = false;
  preempt(now);
  setState(State::LowBattery, now);
  nextYawnAt_ = now + 10u * kYawnMaxMs;            // no more complaints, this is goodbye
  r_.face.setScreen(true);
  setFace(Expression::Sleepy, 400);
  r_.motion.gesture(Gesture::Nap);
  if (!criticalQuiet_) {
    r_.audio.play(Sound::Yawn, true);
    critStored_ = true;
    r_.store.putI(kKeyCritSaid, 1);
  }
  save();
}

void Brain::enterSleep(uint32_t now, bool byCommand) {
  if (state_ == State::Sleep) return;
  preempt(now);
  setState(State::Sleep, now);
  sleepAt_ = now;
  sleepByCommand_ = byCommand;
  // Somebody is (or just was) here: the deep-sleep delay counts from now, not from the last
  // time the owner left hours ago.
  if (byCommand || ownerHere_) ownerLeftAt_ = now;
  setFace(Expression::Asleep, 800);
  r_.face.setScreen(false);
  r_.motion.cancelManeuver();
  r_.motion.stop();
  r_.motion.relax();
  r_.audio.stop();
}

void Brain::wake(uint32_t now) {
  if (state_ != State::Sleep) return;
  sleepByCommand_ = false;
  setState(State::Idle, now);
  ownerLeftAt_ = now;                              // restart the sleep timer
  r_.face.setScreen(true);
  setFace(Expression::Neutral, 600);
  r_.motion.gesture(Gesture::Wake);                // stretch
  r_.audio.play(Sound::ChirpUp, false);
  nextBlinkAt_ = now + 1500;
  nextIdleAt_ = now + 4000;
  scheduleNext(now);                               // a low battery is picked up by powerLayer()
}

}  // namespace troll
