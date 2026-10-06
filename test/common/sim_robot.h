#pragma once
// Troll Bot — a simulated body for the host tests of the real pranks.
//
// Unlike the recording mocks in mock_robot.h, this body lives in simulated time:
//   * SimMotion  maneuvers run for a plausible time and end Done or Failed (configurable),
//                gestures stay busy for as long as the real choreography in hal/motion.cpp
//                takes, the paw position is tracked, the wheels report motorsBusy;
//   * SimAudio   records every sound and stays busy for about the length of that sound;
//   * SimFace    records expressions, captions, the screen and the idle flag;
//   * SimWorld   a scripted timeline of what the sensors would read (ToF, cliff, touch, mic,
//                radar, the fake button) plus the desk the robot drives on;
//   * SimRobot   ties them together and publishes the SensorSnapshot the way hal/sensors.cpp
//                does: objectAhead from the ToF, motorsBusy from the wheels, and the microphone
//                muted while the robot itself makes noise (and 400 ms after).
// Every body call lands in one Trace, in order, so a test can assert on sequences.
//
// Host only (uses the STL). Header-only: include it from one test file per suite.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <functional>
#include <initializer_list>
#include <vector>
#include "config.h"
#include "core/types.h"
#include "core/robot_api.h"
#include "core/prank.h"
#include "mock_robot.h"

namespace troll {
namespace test {

constexpr uint32_t kSimTickMs = 20;   // 50 Hz, like the brain task

// ------------------------------------------------------------ trace
enum class Act : uint8_t {
  Sound, Tone, AudioStop,
  Gesture, Relax,
  ManeuverStart, ManeuverRefused, ManeuverDone, ManeuverFailed, ManeuverCancel, MotionStop, Drive,
  Face, Screen, Flash, Text, Idle,
};

inline const char* actName(Act a) {
  switch (a) {
    case Act::Sound:           return "sound";
    case Act::Tone:            return "tone";
    case Act::AudioStop:       return "audio_stop";
    case Act::Gesture:         return "gesture";
    case Act::Relax:           return "relax";
    case Act::ManeuverStart:   return "man_start";
    case Act::ManeuverRefused: return "man_refused";
    case Act::ManeuverDone:    return "man_done";
    case Act::ManeuverFailed:  return "man_failed";
    case Act::ManeuverCancel:  return "man_cancel";
    case Act::MotionStop:      return "motion_stop";
    case Act::Drive:           return "drive";
    case Act::Face:            return "face";
    case Act::Screen:          return "screen";
    case Act::Flash:           return "flash";
    case Act::Text:            return "text";
    case Act::Idle:            return "idle";
  }
  return "?";
}

struct Rec {
  Act      act;
  int      value;
  uint32_t t;
  float    param;
  char     text[48];
};

// One expected step of a sequence.
struct Step {
  Act act;
  int value;
};
inline Step snd(Sound s) { return Step{Act::Sound, (int)s}; }
inline Step ges(Gesture g) { return Step{Act::Gesture, (int)g}; }
inline Step man(Maneuver m) { return Step{Act::ManeuverStart, (int)m}; }
inline Step manDone(Maneuver m) { return Step{Act::ManeuverDone, (int)m}; }
inline Step manFailed(Maneuver m) { return Step{Act::ManeuverFailed, (int)m}; }
inline Step manRefused(Maneuver m) { return Step{Act::ManeuverRefused, (int)m}; }
inline Step expr(Expression e) { return Step{Act::Face, (int)e}; }
inline Step screen(bool on) { return Step{Act::Screen, on ? 1 : 0}; }
inline Step anyText() { return Step{Act::Text, 0}; }
inline Step relaxed() { return Step{Act::Relax, 0}; }
inline Step flashed() { return Step{Act::Flash, 0}; }

class Trace {
 public:
  std::vector<Rec> recs;

  void add(Act a, int v, uint32_t t, float param = 0, const char* text = nullptr) {
    Rec r;
    r.act = a;
    r.value = v;
    r.t = t;
    r.param = param;
    r.text[0] = 0;
    if (text) {
      strncpy(r.text, text, sizeof(r.text) - 1);
      r.text[sizeof(r.text) - 1] = 0;
    }
    recs.push_back(r);
  }
  void clear() { recs.clear(); }

  int count(Act a, int v) const {
    int n = 0;
    for (const Rec& r : recs) n += (r.act == a && r.value == v) ? 1 : 0;
    return n;
  }
  int count(Step s) const { return count(s.act, s.value); }
  int countAct(Act a) const {
    int n = 0;
    for (const Rec& r : recs) n += (r.act == a) ? 1 : 0;
    return n;
  }
  // Index of the first matching record at or after `from`, -1 when there is none.
  int find(Act a, int v, int from = 0) const {
    for (int i = from < 0 ? 0 : from; i < (int)recs.size(); ++i) {
      if (recs[i].act == a && recs[i].value == v) return i;
    }
    return -1;
  }
  int find(Step s, int from = 0) const { return find(s.act, s.value, from); }
  int findLast(Step s) const {
    for (int i = (int)recs.size() - 1; i >= 0; --i) {
      if (recs[i].act == s.act && recs[i].value == s.value) return i;
    }
    return -1;
  }
  uint32_t timeOf(Step s, int from = 0) const {
    const int i = find(s, from);
    return i < 0 ? 0 : recs[i].t;
  }
  const char* textOf(int nth = 0) const {
    int n = 0;
    for (const Rec& r : recs) {
      if (r.act == Act::Text && n++ == nth) return r.text;
    }
    return "";
  }
  // True when the steps occur in this order; other records may sit in between.
  // `failedAt` receives the index of the first step that was not found.
  bool inOrder(std::initializer_list<Step> steps, int* failedAt = nullptr) const {
    int from = 0, k = 0;
    for (const Step& s : steps) {
      const int i = find(s, from);
      if (i < 0) {
        if (failedAt) *failedAt = k;
        return false;
      }
      from = i + 1;
      ++k;
    }
    return true;
  }
  void dump(uint32_t t0 = 0) const {
    printf("  trace (%u records):\n", (unsigned)recs.size());
    for (const Rec& r : recs) {
      printf("    %7lu ms  %-12s %3d  %.1f  %s\n", (unsigned long)(r.t - t0), actName(r.act),
             r.value, (double)r.param, r.text);
    }
  }
};

// ------------------------------------------------------------ face
struct SimFace : IFace {
  Trace&          trace;
  const uint32_t& now;
  Expression      cur = Expression::Neutral;
  bool            screenOn = true;
  bool            idle = false;
  float           lookX = 0, lookY = 0;
  int             blinks = 0;
  char            lastText[48] = {0};

  SimFace(Trace& t, const uint32_t& n) : trace(t), now(n) {}

  void setExpression(Expression e, uint16_t ms) override {
    cur = e;
    trace.add(Act::Face, (int)e, now, (float)ms);
  }
  Expression expression() const override { return cur; }
  void lookAt(float x, float y, uint16_t) override { lookX = x; lookY = y; }
  void blink() override { ++blinks; }
  void setScreen(bool on) override {
    if (on != screenOn) trace.add(Act::Screen, on ? 1 : 0, now);
    screenOn = on;
  }
  void flash(uint16_t ms) override { trace.add(Act::Flash, 0, now, (float)ms); }
  void showText(const char* utf8, uint16_t ms) override {
    strncpy(lastText, utf8 ? utf8 : "", sizeof(lastText) - 1);
    lastText[sizeof(lastText) - 1] = 0;
    trace.add(Act::Text, 0, now, (float)ms, lastText);
  }
  void setIdle(bool on) override {
    if (on != idle) trace.add(Act::Idle, on ? 1 : 0, now);
    idle = on;
  }
};

// ------------------------------------------------------------ audio
// How long each sound keeps the robot busy, ms (buzzer patterns and the generated wavs).
inline uint32_t soundMs(Sound s) {
  switch (s) {
    case Sound::Beep:          return 80;
    case Sound::ChirpUp:       return 250;
    case Sound::ChirpDown:     return 250;
    case Sound::SmokeDetector: return 70;
    case Sound::Alarm:         return 700;
    case Sound::Tick:          return 30;
    case Sound::Purr:          return 1000;
    case Sound::Raspberry:     return 500;
    case Sound::Scream:        return 1300;
    case Sound::Hehe:          return 700;
    case Sound::EvilLaugh:     return 1800;
    case Sound::Snort:         return 400;
    case Sound::Sigh:          return 1400;
    case Sound::Yawn:          return 1600;
    case Sound::Growl:         return 1000;
    case Sound::Notification:  return 600;
    case Sound::SadTrombone:   return 2200;
    case Sound::Fart:          return 800;
    case Sound::Static:        return 1000;
    case Sound::BlaBla:        return 1000;
    case Sound::Meow:          return 700;
    case Sound::Jingle:        return 1900;
    default:                   return 0;
  }
}

struct SimAudio : IAudio {
  Trace&          trace;
  const uint32_t& now;
  uint32_t        busyUntil = 0;
  bool            everPlayed = false;
  float           volume = 0.6f;

  SimAudio(Trace& t, const uint32_t& n) : trace(t), now(n) {}

  void extend(uint32_t ms, bool interrupt) {
    const bool idle = !everPlayed || (int32_t)(now - busyUntil) >= 0;
    busyUntil = ((interrupt || idle) ? now : busyUntil) + ms;   // queued sounds play one after another
    everPlayed = true;
  }
  void play(Sound s, bool interrupt) override {
    trace.add(Act::Sound, (int)s, now, interrupt ? 1.f : 0.f);
    extend(soundMs(s), interrupt);
  }
  void tone(uint16_t hz, uint16_t ms) override {
    trace.add(Act::Tone, (int)hz, now, (float)ms);
    extend(ms, false);
  }
  void stop() override {
    trace.add(Act::AudioStop, 0, now);
    busyUntil = now;
  }
  bool busy() const override { return everPlayed && (int32_t)(now - busyUntil) < 0; }
  void setVolume(float v) override { volume = v; }
};

// ------------------------------------------------------------ the desk the robot stands on
struct Desk {
  bool     edgeReachable  = true;   // GoToEdge / EdgePeek find an edge
  bool     objectOnEdge   = true;   // FollowEdge finds something in front of the paw
  uint16_t objectMm       = 80;     // ...this far from the ToF
  bool     objectMovable  = true;   // PawSwipe pushes it off the desk
  uint32_t goToEdgeMs     = 4000;
  uint32_t alignMs        = 2500;
  uint32_t followMs       = 6000;
  uint32_t edgePeekMs     = 3000;
  // Timeouts of the real maneuvers (hal/motion.cpp).
  uint32_t goToEdgeTimeoutMs = 12000;
  uint32_t followTimeoutMs   = 25000;
  uint32_t edgePeekTimeoutMs = 12000;
};

// ------------------------------------------------------------ motion
// Length of the real gesture choreographies in hal/motion.cpp, ms.
inline uint32_t gestureMs(Gesture g) {
  switch (g) {
    case Gesture::LookAtOwner: return 550;
    case Gesture::LookAway:    return 650;
    case Gesture::HeadShake:   return 840;
    case Gesture::Nod:         return 760;
    case Gesture::Squirm:      return 980;
    case Gesture::PawWindup:   return 700;
    case Gesture::PawSwipe:    return 620;
    case Gesture::PawTap:      return 560;
    case Gesture::PawRetract:  return 320;
    case Gesture::Bite:        return 600;
    case Gesture::Yap:         return 1270;
    case Gesture::EarsBack:    return 270;
    case Gesture::EarsUp:      return 270;
    case Gesture::EarsPerk:    return 540;
    case Gesture::TailWag:     return 1020;
    case Gesture::TailDroop:   return 700;
    case Gesture::TailFlick:   return 340;
    case Gesture::Flail:       return 2190;
    case Gesture::Shiver:      return 760;
    case Gesture::Nap:         return 950;
    case Gesture::Wake:        return 1870;
    case Gesture::Bow:         return 1320;
    case Gesture::Relax:       return 480;
    default:                   return 0;
  }
}

struct SimMotion : IMotion {
  Trace&          trace;
  const uint32_t& now;
  SensorSnapshot& world;      // the sensor truth: maneuvers move the robot, so they change it
  Desk            desk;

  // ---- configuration
  bool     wheelsEnabled = true;
  bool     refuse[(int)Maneuver::_Count] = {false};   // startManeuver() returns false
  bool     fail[(int)Maneuver::_Count] = {false};     // runs, then ends Failed
  uint32_t failAfterMs = 1000;

  // ---- wheels
  Maneuver      m = Maneuver::None;
  ManeuverState mstate = ManeuverState::Idle;
  float         param = 0;
  uint32_t      startedAt = 0, planMs = 0;
  bool          planFail = false;
  bool          effectDone = false;
  float         left = 0, right = 0;
  bool          driveActive = false;
  uint32_t      driveAt = 0;
  uint32_t      wheelMs = 0;          // total time the wheels were on

  // ---- servos
  Gesture  g = Gesture::None;
  uint32_t gStartedAt = 0;
  float    pawPos = 0;                // 0 retracted .. 1 extended
  float    headPos = 0, jawPos = 0, earL = 0.7f, earR = 0.7f, tailPos = 0;
  bool     limp = true;               // servos detached
  bool     swipeHit = false;
  // The servos are eased on their own: a move that was commanded finishes even when the
  // gesture that commanded it is replaced by another one.
  bool     pawHoming = false;         // the paw is on its way back to 0
  uint32_t pawHomeAt = 0;
  float    ownerHeading = 0;

  SimMotion(Trace& t, const uint32_t& n, SensorSnapshot& w) : trace(t), now(n), world(w) {}

  static float speedFraction(float v) {
    return ((float)MOTOR_MIN_DUTY + fabsf(v) * (float)(MOTOR_MAX_DUTY - MOTOR_MIN_DUTY)) /
           (float)MOTOR_MAX_DUTY;
  }
  static uint32_t straightMs(float cm, float duty) {
    return (uint32_t)(fabsf(cm) / (MOTION_CM_PER_S * speedFraction(duty)) * 1000.f);
  }
  static uint32_t turnMs(float deg) {
    return (uint32_t)(fabsf(deg) / (MOTION_DEG_PER_S * speedFraction(0.5f)) * 1000.f) + 100;
  }

  bool motorsBusy() const {
    return (mstate == ManeuverState::Running && m != Maneuver::Stop) ||
           (driveActive && (left != 0.f || right != 0.f));
  }

  // ---- IMotion: wheels
  void drive(float l, float r) override {
    if (!wheelsEnabled) l = r = 0;
    trace.add(Act::Drive, 0, now, l);
    left = l;
    right = r;
    driveActive = fabsf(l) >= 0.02f || fabsf(r) >= 0.02f;
    driveAt = now;
    if (mstate == ManeuverState::Running) mstate = ManeuverState::Idle;
  }
  void stop() override {
    trace.add(Act::MotionStop, 0, now);
    left = right = 0;
    driveActive = false;
    if (mstate == ManeuverState::Running) mstate = ManeuverState::Idle;
  }
  bool startManeuver(Maneuver mm, float p) override {
    const int i = (int)mm;
    if (mm == Maneuver::None || mm >= Maneuver::_Count || !(p == p) ||
        (mm != Maneuver::Stop && !wheelsEnabled) || refuse[i]) {
      trace.add(Act::ManeuverRefused, i, now, p);
      return false;
    }
    trace.add(Act::ManeuverStart, i, now, p);
    m = mm;
    param = p;
    mstate = ManeuverState::Running;
    startedAt = now;
    effectDone = false;
    left = right = 0;
    driveActive = false;
    plan();
    return true;
  }
  ManeuverState maneuverState() const override { return mstate; }
  void cancelManeuver() override {
    trace.add(Act::ManeuverCancel, (int)m, now);
    mstate = ManeuverState::Idle;
    m = Maneuver::None;
  }

  // ---- IMotion: servos
  void head(float pos, uint16_t) override { headPos = pos; limp = false; }
  void paw(float pos, uint16_t) override { pawPos = pos; pawHoming = false; limp = false; }
  void jaw(float pos, uint16_t) override { jawPos = pos; limp = false; }
  void ears(float l, float r, uint16_t) override { earL = l; earR = r; limp = false; }
  void tail(float pos, uint16_t) override { tailPos = pos; limp = false; }
  void gesture(Gesture gg) override {
    if (gg >= Gesture::_Count) return;
    trace.add(Act::Gesture, (int)gg, now);
    g = gg;
    gStartedAt = now;
    swipeHit = false;
    if (gg != Gesture::None) limp = false;
    switch (gg) {
      case Gesture::PawSwipe:   pawPos = 1.f; pawHoming = false; break;   // on its way out
      case Gesture::PawWindup:  pawPos = 0.115f; pawHoming = false; break;
      case Gesture::PawTap:     pawPos = 0.35f; pawHoming = false; break;
      case Gesture::Wake:       pawPos = 0.35f; pawHoming = false; break;
      case Gesture::Bow:        pawPos = 0.6f; pawHoming = false; break;
      case Gesture::Flail:      pawPos = 0.5f; pawHoming = false; break;
      case Gesture::PawRetract: homePaw(300); break;
      case Gesture::Nap:        homePaw(700); break;
      default: break;
    }
  }
  void homePaw(uint32_t ms) {
    pawHoming = true;
    pawHomeAt = now + ms;
  }
  bool gestureBusy() const override { return g != Gesture::None; }
  void relax() override {
    trace.add(Act::Relax, 0, now);
    g = Gesture::Relax;
    gStartedAt = now;
    homePaw(450);                     // neutral pose first, then limp
    left = right = 0;
    driveActive = false;
    if (mstate == ManeuverState::Running) mstate = ManeuverState::Idle;
  }
  void setOwnerHeading(float deg) override { ownerHeading = deg; }

  // ---- simulation
  void tick() {
    tickGesture();
    tickManeuver();
    if (driveActive && now - driveAt > 2000) driveActive = false;   // a direct drive() expires
    if (motorsBusy()) wheelMs += kSimTickMs;
  }

 private:
  void plan() {
    planFail = fail[(int)m];
    planMs = failAfterMs;
    if (planFail) return;
    switch (m) {
      case Maneuver::Stop:     planMs = 0; break;
      case Maneuver::Forward:
        if (world.cliff[0] || world.cliff[1]) { planFail = true; planMs = 0; break; }
        planMs = straightMs(param > 0 ? param : 5.f, 0.6f);
        break;
      case Maneuver::Backward:
        if (world.cliff[2]) { planFail = true; planMs = 0; break; }
        planMs = straightMs(param > 0 ? param : 5.f, 0.6f);
        break;
      case Maneuver::Turn:          planMs = turnMs(param); break;
      case Maneuver::TurnToHeading: planMs = turnMs(wrapDeg(param - world.heading)); break;
      case Maneuver::GoToEdge:
        if (desk.edgeReachable) planMs = desk.goToEdgeMs;
        else { planFail = true; planMs = desk.goToEdgeTimeoutMs; }
        break;
      case Maneuver::AlignEdgeRight: planMs = desk.alignMs; break;
      case Maneuver::FollowEdge:
        if (desk.objectOnEdge) planMs = desk.followMs;
        else { planFail = true; planMs = desk.followTimeoutMs; }
        break;
      case Maneuver::EdgePeek:
        if (desk.edgeReachable) planMs = desk.edgePeekMs;
        else { planFail = true; planMs = desk.edgePeekTimeoutMs; }
        break;
      case Maneuver::Dodge:  planMs = straightMs(5.f, 0.9f) + turnMs(30.f); break;
      case Maneuver::Wiggle: planMs = param > 0 ? (uint32_t)param : 400; break;
      case Maneuver::Wander: planMs = (uint32_t)((param > 0 ? param : 20.f) * 1000.f); break;
      default:               planFail = true; planMs = 0; break;
    }
  }

  void finish(ManeuverState st) {
    trace.add(st == ManeuverState::Done ? Act::ManeuverDone : Act::ManeuverFailed, (int)m, now);
    mstate = st;
  }

  void tickManeuver() {
    if (mstate != ManeuverState::Running) return;
    // Wheel safety of the real motion task: in the air or on its back nothing drives.
    if ((world.lifted || world.flipped || world.freeFall) && m != Maneuver::Wiggle) {
      finish(ManeuverState::Failed);
      return;
    }
    const uint32_t e = now - startedAt;
    // The robot has backed away from the edge halfway through a reverse move.
    if (!planFail && !effectDone && (m == Maneuver::Backward || m == Maneuver::Dodge) &&
        e >= planMs / 2) {
      effectDone = true;
      world.cliff[0] = world.cliff[1] = false;
      if (world.tofMm < 8000) world.tofMm = (uint16_t)(world.tofMm + 50);
    }
    if (e < planMs) return;
    if (planFail) {
      finish(ManeuverState::Failed);
      return;
    }
    switch (m) {
      case Maneuver::Turn:           world.heading = wrapDeg(world.heading + param); break;
      case Maneuver::TurnToHeading:  world.heading = wrapDeg(param); break;
      case Maneuver::AlignEdgeRight: world.heading = wrapDeg(world.heading - 90.f); break;
      case Maneuver::GoToEdge:       world.cliff[0] = world.cliff[1] = false; break;   // backed off 2 cm
      case Maneuver::FollowEdge:     world.tofMm = desk.objectMm; break;
      case Maneuver::EdgePeek:       world.cliff[0] = world.cliff[1] = true; break;    // nose over the edge
      default: break;
    }
    finish(ManeuverState::Done);
  }

  void tickGesture() {
    if (pawHoming && (int32_t)(now - pawHomeAt) >= 0) {
      pawHoming = false;
      pawPos = 0;
    }
    if (g == Gesture::None) return;
    const uint32_t e = now - gStartedAt;
    if (g == Gesture::PawSwipe && !swipeHit && e >= 200) {       // the whack lands, the paw returns
      swipeHit = true;
      pawHoming = true;
      pawHomeAt = gStartedAt + 600;
      if (desk.objectMovable && world.tofMm < TOF_OBJECT_MM) world.tofMm = TOF_NONE_MM;
    }
    if (e < gestureMs(g)) return;
    switch (g) {                                                  // the pose the gesture ends in
      case Gesture::PawTap:
      case Gesture::Flail:
      case Gesture::Wake:
      case Gesture::Bow:
        pawPos = 0;
        break;
      case Gesture::Relax:
        limp = true;
        break;
      default:
        break;
    }
    g = Gesture::None;
  }
};

// ------------------------------------------------------------ scripted sensors
struct SimWorld {
  SensorSnapshot raw;                       // what the sensors read, the robot's own noise aside
  struct Cue {
    uint32_t at;                            // ms after t0
    std::function<void(SensorSnapshot&)> fn;
    bool     fired;
  };
  std::vector<Cue> cues;                    // sorted by time from `next` on
  size_t   next = 0;
  bool     dirty = false;
  uint32_t t0 = 0;                          // cue times count from here (the start of the prank)

  void at(uint32_t ms, std::function<void(SensorSnapshot&)> fn) {
    cues.push_back(Cue{ms, fn, false});
    dirty = true;
  }
  void apply(uint32_t now) {
    if (dirty) {
      std::stable_sort(cues.begin() + (long)next, cues.end(),
                       [](const Cue& a, const Cue& b) { return a.at < b.at; });
      dirty = false;
    }
    while (next < cues.size() && (int32_t)(now - (t0 + cues[next].at)) >= 0) {
      cues[next].fired = true;
      cues[next].fn(raw);
      ++next;
    }
  }

  // ---- owner (radar)
  void owner(bool present, uint16_t distCm = 80, bool moving = false) {
    raw.radarOk = true;
    raw.ownerPresent = present;
    raw.ownerDistCm = present ? distCm : 0;
    raw.ownerMoving = present && moving;
  }
  void ownerAt(uint32_t ms, bool present, uint16_t distCm = 80, bool moving = false) {
    at(ms, [=](SensorSnapshot& s) {
      s.radarOk = true;
      s.ownerPresent = present;
      s.ownerDistCm = present ? distCm : 0;
      s.ownerMoving = present && moving;
    });
  }
  // ---- ToF
  void tofAt(uint32_t ms, uint16_t mm) {
    at(ms, [=](SensorSnapshot& s) { s.tofMm = mm; });
  }
  // A hand coming closer: from `fromMm` to `toMm` between a and b, one step per tick.
  void tofRamp(uint32_t a, uint32_t b, uint16_t fromMm, uint16_t toMm) {
    for (uint32_t t = a; t <= b; t += kSimTickMs) {
      const float k = b > a ? (float)(t - a) / (float)(b - a) : 1.f;
      tofAt(t, (uint16_t)((float)fromMm + ((float)toMm - (float)fromMm) * k));
    }
  }
  // ---- touch pads: 0 head, 1 back, 2 nose
  void touchBetween(uint8_t pad, uint32_t a, uint32_t b) {
    at(a, [=](SensorSnapshot& s) { s.touch[pad] = true; s.touchSince[pad] = 1; });
    at(b, [=](SensorSnapshot& s) { s.touch[pad] = false; s.touchSince[pad] = 0; });
  }
  // ---- the fake power button
  void pressAt(uint32_t ms, uint32_t holdMs = 160) {
    at(ms, [](SensorSnapshot& s) { s.fakeButton = true; });
    at(ms + holdMs, [](SensorSnapshot& s) { s.fakeButton = false; });
  }
  // ---- microphone. A clap: a 40 ms spike out of silence, the envelope trails for 100 ms.
  void clapAt(uint32_t ms) {
    at(ms, [](SensorSnapshot& s) { s.micPeak = 1600; s.micEnvelope = 800; });
    at(ms + 40, [](SensorSnapshot& s) { s.micPeak = 60; s.micEnvelope = 400; });
    at(ms + 140, [](SensorSnapshot& s) { s.micPeak = 30; s.micEnvelope = 30; });
  }
  // Shouting: sustained, and louder than the clap threshold.
  void shoutBetween(uint32_t a, uint32_t b) {
    at(a, [](SensorSnapshot& s) { s.micPeak = 1300; s.micEnvelope = 1000; s.talking = true; });
    at(b, [](SensorSnapshot& s) { s.micPeak = 30; s.micEnvelope = 30; s.talking = false; });
  }
  void talkBetween(uint32_t a, uint32_t b) {
    at(a, [](SensorSnapshot& s) { s.micPeak = 420; s.micEnvelope = 350; s.talking = true; });
    at(b, [](SensorSnapshot& s) { s.micPeak = 30; s.micEnvelope = 30; s.talking = false; });
  }
};

// ------------------------------------------------------------ the whole simulated robot
struct SimRobot {
  // Same constants as hal/sensors.cpp and hal/mic.cpp.
  static constexpr uint32_t kMicHoldMs  = 400;   // MIC_SELF_NOISE_HOLD_MS
  static constexpr uint32_t kTalkHoldMs = 700;   // TALK_HOLD_MS: "talking" needs this long to rise

  uint32_t       now = 10000;
  Trace          trace;
  SimWorld       world;
  SimFace        face{trace, now};
  SimMotion      motion{trace, now, world.raw};
  SimAudio       audio{trace, now};
  MockComms      comms;
  MockStore      store;
  MockPower      power;
  IRobot         api{face, motion, audio, comms, store, power};
  SensorSnapshot snap;                    // what the brain and the pranks get
  bool           muteModel = true;        // the microphone is deaf to the robot's own noise
  bool           wasNoisy = false;
  uint32_t       lastNoiseAt = 0;
  bool           micWasMuted = false;
  uint32_t       talkOkAt = 0;

  SimRobot() {
    world.t0 = now;
    world.raw.t = now;
    talkOkAt = now;
    publish();
  }

  Desk& desk() { return motion.desk; }

  bool selfNoisy() const { return audio.busy() || motion.gestureBusy() || motion.motorsBusy(); }
  bool micMuted() const {
    return muteModel && (selfNoisy() || (wasNoisy && now - lastNoiseAt < kMicHoldMs));
  }

  void publish() {
    snap = world.raw;
    snap.t = now;
    snap.motorsBusy = motion.motorsBusy();
    snap.objectAhead = snap.tofMm < TOF_OBJECT_MM;
    if (selfNoisy()) {
      wasNoisy = true;
      lastNoiseAt = now;
    }
    const bool muted = micMuted();
    if (muted) {
      micWasMuted = true;
    } else if (micWasMuted) {             // just unmuted: the talk detector starts over
      micWasMuted = false;
      talkOkAt = now + kTalkHoldMs;
    }
    if (muted) {
      snap.micPeak = 0;
      snap.micEnvelope = 0;
      snap.talking = false;
    } else if (snap.talking && (int32_t)(now - talkOkAt) < 0) {
      snap.talking = false;
    }
  }

  // One 20 ms step of the world and the body. The caller then ticks the prank or the brain.
  void step() {
    now += kSimTickMs;
    world.apply(now);
    motion.tick();
    publish();
  }

  // The body after a prank: nothing drives, the paw is in, the screen is on.
  bool wheelsQuiet() const {
    return motion.mstate != ManeuverState::Running && !motion.motorsBusy();
  }
  bool pawRetracted() const { return motion.pawPos < 0.05f; }
};

}  // namespace test
}  // namespace troll
