#pragma once
// Troll Bot — the brain. Pure C++ so it runs in host tests.
//
// Priority layers, top wins:
//   1. Safety   — falling, lifted, flipped, critical battery
//   2. Reflexes — touch, shake, put down, shouting, fake button
//   3. Prank    — chosen by mood + learned weights (bandit), one at a time
//   4. Idle     — blinking, glancing, sighing, dozing
//
// A prank that only waits in the background (smoke_det, echo, ...) does not own the body:
// light reflexes and idle fidgets keep running on top of it. Every other prank is exclusive.
//
// The brain is driven from a single task: onEvent() for edges, tick() at 50 Hz.
#include "types.h"
#include "robot_api.h"
#include "prank.h"

namespace troll {

class Brain {
 public:
  Brain(IRobot& r, Settings& cfg, Rng& rng);

  // Call once. Loads learned weights and mood from the store. resumed: the firmware booted by
  // itself (timer wake from deep sleep), nobody switched the robot on: no honeymoon, and the
  // presence fallback starts from "nobody here".
  void begin(uint32_t now, bool resumed = false);
  // Register pranks before begin(). Pointers must outlive the brain.
  bool addPrank(Prank* p);

  void onEvent(const Event& e, uint32_t now);
  void tick(const SensorSnapshot& s, uint32_t now);

  // Commands from the web panel / test harness (already on the brain task).
  void command(const Command& c, uint32_t now);
  bool forcePrank(const char* name, uint32_t now);
  void stopPrank(uint32_t now);
  // Pause (CmdId::Pause): the running prank is aborted, the wheels and the sound stop, and the
  // brain leaves the body alone until resumed: no pranks, no reflexes, no idle fidgets, mood
  // frozen. Events are still logged. Used by the self-test and the bring-up console.
  void setPaused(bool on, uint32_t now);
  bool paused() const { return paused_; }

  // Introspection.
  State       state() const { return state_; }
  const Mood& mood() const { return mood_; }
  Mood&       mood() { return mood_; }
  const char* currentPrankName() const;
  bool        ownerHere() const { return ownerHere_; }
  bool        quietHours() const { return quietHours_; }
  void        telemetry(Telemetry& t, uint32_t now) const;
  uint8_t     prankCount() const { return prankCount_; }
  Prank*      prank(uint8_t i) const { return i < prankCount_ ? pranks_[i] : nullptr; }
  Prank*      findPrank(const char* name) const;

  // Persist mood + learning now (also done periodically).
  void save();

 private:
  // ---- layers
  void safetyLayer(uint32_t now);
  void reflexLayer(const Event& e, uint32_t now);
  void prankLayer(uint32_t now);
  void idleLayer(uint32_t now);

  // ---- scheduling & learning
  void   scheduleNext(uint32_t now);
  Prank* pickPrank(uint32_t now);
  bool   prankAllowed(const Prank* p, uint32_t now) const;
  void   startPrank(Prank* p, uint32_t now, bool forced);
  void   finishPrank(uint32_t now, bool aborted);
  void   noteReaction(const Event& e, uint32_t now);
  void   learn(uint32_t now);

  // ---- mood
  void moodTick(float dtS);

  // ---- state helpers
  void setState(State s, uint32_t now);
  bool inQuietHours() const;
  Ctx  ctx(uint32_t now);

  // ---- private additions (brain.cpp internals)
  // Short non-blocking choreographies played in State::Reflex, stepped by reflexStep().
  enum class Reflex : uint8_t {
    None = 0,
    Pet,            // short head pet: Pleased for a second
    PetSuspicious,  // every third pet in a row: side-eye
    Annoyed,        // head held too long: look away, snort
    Bite,           // ...or, with a grudge, bite and growl
    Back,           // back touched: shiver, tail flick
    Nose,           // nose touched: snort, head shake, surprised
    ShakeDizzy,     // shaken: dizzy, then Offended
    Flipped,        // upside down: flail and alarm until upright
    Recover,        // dizzy + head shake, then neutral (after Dead / Upright)
    Loud,           // shouted at: smug hehe
    Arrived,        // owner came back: look away, smug
    LeanIn,         // owner leaning in: innocent
    Charger,        // charger connected: pleased, purr
    Bump,           // bumped: surprised glance
    Refuse          // fake button without the no_off prank: head shake, hehe
  };
  void   stateLayer(uint32_t now);          // per-state timers (reflex steps, held, dead, ...)
  void   updateOwner(uint32_t now);         // ownerHere_ from radar or the touch/sound fallback
  void   moodEvent(const Event& e);         // instantaneous mood deltas per event
  void   preempt(uint32_t now);             // abort the prank / scheming / reflex in progress
  bool   prankAllowed(const Prank* p, uint32_t now, bool ignoreCooldown) const;
  bool   inHoneymoon(uint32_t now) const;
  void   beginScheming(Prank* p, uint32_t now);
  void   cancelScheming();
  void   startReflex(Reflex k, uint32_t now, State returnTo);
  void   reflexStep(uint32_t now);
  void   endReflex(uint32_t now);
  bool   canReflex() const;                 // a light reflex may start / replace the current one
  State  lightReturn() const;               // where a light reflex returns to
  void   enterFalling(uint32_t now);
  void   enterDead(uint32_t now);
  void   leaveDead(uint32_t now);
  void   enterHeld(uint32_t now);
  void   onPutDown(uint32_t now);
  void   enterFlipped(uint32_t now);
  void   enterOffended(uint32_t now, uint32_t until);
  void   enterLowBattery(uint32_t now);
  void   enterCritical(uint32_t now);
  void   enterSleep(uint32_t now, bool byCommand);
  void   wake(uint32_t now);
  void   onFakeButton(uint32_t now);
  void   setFace(Expression e, uint16_t ms = 250);
  bool   currentIs(const char* name) const;
  void   resetLearning();
  static bool isTouch(Ev t);
  static bool isHeard(Ev t);
  static bool wakesUp(Ev t);
  static bool isReaction(Ev t);
  // ---- private additions (review fixes)
  void   powerLayer(uint32_t now);          // goodbye delay, level-triggered low battery
  bool   batterySensed() const;             // false = USB only / switch off / divider not wired
  bool   selfNoisy(uint32_t now) const;     // the robot itself is making noise: the mic is deaf
  static bool isBackground(const Prank* p); // prank that only waits and leaves the body free
  bool   backgroundRunning() const;         // such a prank is current and not driving right now
  // ---- private additions (diagnostics)
  void   logf(const char* fmt, ...) const   // one line to IRobot::log, no-op without a sink
#if defined(__GNUC__)
      __attribute__((format(printf, 2, 3)))
#endif
      ;

  IRobot&   r_;
  Settings& cfg_;
  Rng&      rng_;

  static constexpr uint8_t kMaxPranks = 24;
  Prank*    pranks_[kMaxPranks] = {nullptr};
  uint8_t   prankCount_ = 0;

  State     state_ = State::Boot;
  uint32_t  stateSince_ = 0;
  Mood      mood_;
  SensorSnapshot s_;
  uint32_t  now_ = 0;
  uint32_t  bootAt_ = 0;
  uint32_t  lastTick_ = 0;
  uint32_t  lastSave_ = 0;

  bool      ownerHere_ = false;
  uint32_t  ownerSeenAt_ = 0;
  uint32_t  ownerLeftAt_ = 0;
  float     ownerHeading_ = 0;
  bool      quietHours_ = false;

  // prank bookkeeping
  Prank*    current_ = nullptr;
  bool      currentForced_ = false;
  uint32_t  currentStartedAt_ = 0;
  uint32_t  currentEndedAt_ = 0;
  bool      watchingReaction_ = false;
  bool      reacted_ = false;
  uint32_t  nextPrankAt_ = 0;
  uint32_t  schemingUntil_ = 0;
  Prank*    scheduled_ = nullptr;

  // reflex bookkeeping
  uint32_t  reflexUntil_ = 0;
  uint32_t  offendedUntil_ = 0;
  uint32_t  deadSince_ = 0;
  uint32_t  lastTouchAt_ = 0;
  uint32_t  lastLoudAt_ = 0;
  uint32_t  petStreak_ = 0;

  // idle bookkeeping
  uint32_t  nextIdleAt_ = 0;
  uint32_t  nextBlinkAt_ = 0;
  uint32_t  sleepAt_ = 0;

  // pending sleep
  bool      deepSleepRequested_ = false;
  bool      sleepByCommand_ = false;

  // reflex machine (private additions)
  Reflex    reflex_ = Reflex::None;
  uint8_t   reflexStep_ = 0;
  State     reflexReturn_ = State::Idle;

  // scheduling / learning bookkeeping (private additions)
  Prank*    watched_ = nullptr;        // prank whose reaction window is open
  Prank*    lastPrank_ = nullptr;      // not twice in a row
  bool      honeymoonActive_ = false;
  uint8_t   schedToxicity_ = 0;        // reschedule when the dial moves

  // owner / handling bookkeeping (private additions)
  uint32_t  lastHumanAt_ = 0;          // last touch / sound / arrival (radar fallback)
  uint32_t  lastPetAt_ = 0;
  uint32_t  liftedSeenAt_ = 0;
  uint32_t  vbatOkAt_ = 0;
  uint32_t  nextProtestAt_ = 0;        // Held: protest beeps
  uint32_t  tromboneAt_ = 0;           // Dead: sad trombone
  bool      tromboneDone_ = false;
  uint32_t  nextYawnAt_ = 0;           // LowBattery: complaints
  bool      criticalSaid_ = false;
  uint32_t  criticalAt_ = 0;           // when the goodbye started; deep sleep follows later
  bool      criticalQuiet_ = false;    // goodbye was said before the last deep sleep: no repeat
  bool      critStored_ = false;       // mirror of the persisted "goodbye already said" flag
  uint32_t  vbatNotLowAt_ = 0;         // last time the battery was not low (level trigger)

  // self-noise / prank bookkeeping (private additions)
  uint32_t  selfNoiseUntil_ = 0;       // own sound / motors / servos: ignore the mic until then
  bool      prankMoved_ = false;       // the current prank has driven the wheels
  bool      resumed_ = false;          // booted by the deep-sleep timer, not by a person

  // diagnostics (private additions)
  bool      paused_ = false;
  uint8_t   moodLogS_ = 0;             // seconds since the last [MOOD] line

  // face / idle bookkeeping (private additions)
  bool      sleepyFace_ = false;
  bool      faceResetPending_ = false;
  uint32_t  faceResetAt_ = 0;
  uint8_t   idlePending_ = 0;          // 1 = "look away" follows "look at owner"
  uint32_t  idleStepAt_ = 0;

  // Kept for compatibility; the array bound above uses kMaxPranks (a constexpr member
  // function cannot be used in a constant expression inside its own class body).
  static constexpr uint8_t MAX_PRANKS_INTERNAL() { return kMaxPranks; }
};

}  // namespace troll
