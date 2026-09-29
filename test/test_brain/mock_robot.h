#pragma once
// Troll Bot — host-test doubles for the body. Every IRobot interface is implemented by a
// recorder that stores the last call and per-enum counters, so a test can ask "was Scream
// played?", "which gesture came last?", "is the screen off?". Plus a deterministic xorshift
// Rng source and a configurable FakePrank.
#include <stdint.h>
#include <string.h>
#include "core/types.h"
#include "core/robot_api.h"
#include "core/prank.h"

namespace troll {
namespace test {

// ------------------------------------------------------------ face
struct MockFace : IFace {
  Expression last = Expression::Neutral;
  int  exprCount[(int)Expression::_Count] = {0};
  int  sets = 0, looks = 0, blinks = 0, flashes = 0, texts = 0;
  bool screen = true;
  bool idle = false;
  char lastText[64] = {0};

  void setExpression(Expression e, uint16_t) override {
    last = e;
    ++sets;
    if ((int)e < (int)Expression::_Count) ++exprCount[(int)e];
  }
  Expression expression() const override { return last; }
  void lookAt(float, float, uint16_t) override { ++looks; }
  void blink() override { ++blinks; }
  void setScreen(bool on) override { screen = on; }
  void flash(uint16_t) override { ++flashes; }
  void showText(const char* utf8, uint16_t) override {
    ++texts;
    strncpy(lastText, utf8 ? utf8 : "", sizeof(lastText) - 1);
    lastText[sizeof(lastText) - 1] = 0;
  }
  void setIdle(bool on) override { idle = on; }

  int  saw(Expression e) const { return (int)e < (int)Expression::_Count ? exprCount[(int)e] : 0; }
  void resetCalls() {
    memset(exprCount, 0, sizeof(exprCount));
    sets = looks = blinks = flashes = texts = 0;
    lastText[0] = 0;
  }
};

// ------------------------------------------------------------ motion
struct MockMotion : IMotion {
  float    left = 0, right = 0;
  int      drives = 0, stops = 0, cancels = 0, relaxes = 0, maneuvers = 0, gestures = 0;
  Maneuver lastManeuver = Maneuver::None;
  float    lastParam = 0;
  ManeuverState mstate = ManeuverState::Idle;   // what maneuverState() reports; tests set it
  bool     acceptManeuvers = true;              // startManeuver() return value
  Gesture  lastGesture = Gesture::None;
  int      gestureCount[(int)Gesture::_Count] = {0};
  bool     busy = false;
  float    headPos = 0, pawPos = 0, jawPos = 0, earL = 0, earR = 0, tailPos = 0;
  float    ownerHeading = 0;

  void drive(float l, float r) override { left = l; right = r; ++drives; }
  void stop() override { left = right = 0; ++stops; }
  bool startManeuver(Maneuver m, float param) override {
    lastManeuver = m;
    lastParam = param;
    ++maneuvers;
    if (acceptManeuvers) mstate = ManeuverState::Running;
    return acceptManeuvers;
  }
  ManeuverState maneuverState() const override { return mstate; }
  void cancelManeuver() override { ++cancels; mstate = ManeuverState::Idle; }
  void head(float pos, uint16_t) override { headPos = pos; }
  void paw(float pos, uint16_t) override { pawPos = pos; }
  void jaw(float pos, uint16_t) override { jawPos = pos; }
  void ears(float l, float r, uint16_t) override { earL = l; earR = r; }
  void tail(float pos, uint16_t) override { tailPos = pos; }
  void gesture(Gesture g) override {
    lastGesture = g;
    ++gestures;
    if ((int)g < (int)Gesture::_Count) ++gestureCount[(int)g];
  }
  bool gestureBusy() const override { return busy; }
  void relax() override { ++relaxes; }
  void setOwnerHeading(float deg) override { ownerHeading = deg; }

  int  saw(Gesture g) const { return (int)g < (int)Gesture::_Count ? gestureCount[(int)g] : 0; }
  void resetCalls() {
    memset(gestureCount, 0, sizeof(gestureCount));
    drives = stops = cancels = relaxes = maneuvers = gestures = 0;
    lastGesture = Gesture::None;
    lastManeuver = Maneuver::None;
  }
};

// ------------------------------------------------------------ audio
struct MockAudio : IAudio {
  Sound lastSound = Sound::None;
  bool  lastInterrupt = false;
  int   plays = 0, tones = 0, stops = 0;
  int   soundCount[(int)Sound::_Count] = {0};
  uint16_t lastToneHz = 0;
  bool  busyFlag = false;
  float volume = 0;

  void play(Sound s, bool interrupt) override {
    lastSound = s;
    lastInterrupt = interrupt;
    ++plays;
    if ((int)s < (int)Sound::_Count) ++soundCount[(int)s];
  }
  void tone(uint16_t hz, uint16_t) override { lastToneHz = hz; ++tones; }
  void stop() override { ++stops; }
  bool busy() const override { return busyFlag; }
  void setVolume(float v) override { volume = v; }

  int  saw(Sound s) const { return (int)s < (int)Sound::_Count ? soundCount[(int)s] : 0; }
  void resetCalls() {
    memset(soundCount, 0, sizeof(soundCount));
    plays = tones = stops = 0;
    lastSound = Sound::None;
  }
};

// ------------------------------------------------------------ comms
struct MockComms : IComms {
  char      lastTelegram[160] = {0};
  int       telegrams = 0;
  bool      telegramOk = true;
  bool      hidOk = false;
  HidAction lastHid = HidAction::None;
  int       hids = 0;
  bool      timeOk = false;
  uint8_t   hour = 12;
  bool      wifi = false;

  bool telegram(const char* utf8) override {
    ++telegrams;
    strncpy(lastTelegram, utf8 ? utf8 : "", sizeof(lastTelegram) - 1);
    lastTelegram[sizeof(lastTelegram) - 1] = 0;
    return telegramOk;
  }
  bool hidReady() const override { return hidOk; }
  void hid(HidAction a) override { lastHid = a; ++hids; }
  bool timeValid() const override { return timeOk; }
  uint8_t localHour() const override { return hour; }
  bool wifiUp() const override { return wifi; }
};

// ------------------------------------------------------------ store (tiny key → value map)
struct MockStore : IStore {
  struct Entry {
    char    key[16];
    bool    isFloat;
    float   f;
    int32_t i;
  };
  static constexpr int kMax = 96;
  Entry entries[kMax];
  int   count = 0;
  int   writes = 0;

  int find(const char* key) const {
    for (int k = 0; k < count; ++k) {
      if (strncmp(entries[k].key, key, sizeof(entries[k].key)) == 0) return k;
    }
    return -1;
  }
  Entry& slot(const char* key) {
    int k = find(key);
    if (k < 0) {
      k = count < kMax ? count++ : kMax - 1;   // overflow overwrites the last slot (tests are small)
      memset(&entries[k], 0, sizeof(Entry));
      strncpy(entries[k].key, key, sizeof(entries[k].key) - 1);
    }
    return entries[k];
  }
  float getF(const char* key, float def) override {
    const int k = find(key);
    return (k >= 0 && entries[k].isFloat) ? entries[k].f : def;
  }
  void putF(const char* key, float v) override {
    Entry& e = slot(key);
    e.isFloat = true;
    e.f = v;
    ++writes;
  }
  int32_t getI(const char* key, int32_t def) override {
    const int k = find(key);
    return (k >= 0 && !entries[k].isFloat) ? entries[k].i : def;
  }
  void putI(const char* key, int32_t v) override {
    Entry& e = slot(key);
    e.isFloat = false;
    e.i = v;
    ++writes;
  }
  bool has(const char* key) const { return find(key) >= 0; }
};

// ------------------------------------------------------------ power
struct MockPower : IPower {
  int      requests = 0;
  uint32_t lastWakeMs = 0;
  void requestDeepSleep(uint32_t wakeAfterMs) override { ++requests; lastWakeMs = wakeAfterMs; }
};

// ------------------------------------------------------------ the whole body
struct MockRobot {
  MockFace   face;
  MockMotion motion;
  MockAudio  audio;
  MockComms  comms;
  MockStore  store;
  MockPower  power;
  IRobot     api{face, motion, audio, comms, store, power};

  void resetCalls() {
    face.resetCalls();
    motion.resetCalls();
    audio.resetCalls();
  }
};

// ------------------------------------------------------------ deterministic random source
// xorshift32; plug TestRng::next into Rng::next. Reseed per test for reproducibility.
struct TestRng {
  inline static uint32_t state = 0x9E3779B9u;
  static void seed(uint32_t s) { state = s ? s : 0x9E3779B9u; }
  static uint32_t next() {
    uint32_t x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
  }
};

// ------------------------------------------------------------ configurable prank
// Runs for `ticksToRun` update() calls (0 = finishes on the first update) and records the
// lifecycle. Everything the brain asks about is a public field.
struct FakePrank : Prank {
  char     name_[16] = "fake";
  char     title_[32] = "Фейк";
  float    scoreValue = 1.0f;
  uint8_t  minTox = 1;
  bool     owner = true, wheels = false, hid = false, tg = false, noise = true;
  bool     inBackground = false;
  uint32_t cooldown = 60u * 1000u;
  uint32_t window = 20000;
  int      ticksToRun = 0;

  int  starts = 0, updates = 0, aborts = 0;
  bool running = false;
  int  remaining = 0;
  uint32_t lastStartAt = 0;
  bool lastFilmMode = false;
  bool lastOwnerHere = false;

  explicit FakePrank(const char* n = "fake") { setName(n); }
  void setName(const char* n) {
    strncpy(name_, n, sizeof(name_) - 1);
    name_[sizeof(name_) - 1] = 0;
  }

  const char* name() const override { return name_; }
  const char* title() const override { return title_; }
  uint8_t  minToxicity() const override { return minTox; }
  bool     needsOwner() const override { return owner; }
  bool     needsWheels() const override { return wheels; }
  bool     needsHid() const override { return hid; }
  bool     needsTelegram() const override { return tg; }
  bool     makesNoise() const override { return noise; }
  bool     background() const override { return inBackground; }
  uint32_t cooldownMs() const override { return cooldown; }
  uint32_t reactionWindowMs() const override { return window; }

  float score(const Ctx&) const override { return scoreValue; }
  void start(Ctx& c) override {
    ++starts;
    running = true;
    remaining = ticksToRun;
    lastStartAt = c.now;
    lastFilmMode = c.filmMode;
    lastOwnerHere = c.ownerHere;
  }
  bool update(Ctx&) override {
    ++updates;
    if (remaining <= 0) {
      running = false;
      return false;
    }
    --remaining;
    return true;
  }
  void abort(Ctx&) override {
    ++aborts;
    running = false;
  }
};

}  // namespace test
}  // namespace troll
