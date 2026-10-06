#pragma once
// Troll Bot — the body as seen by the brain. Pure interfaces, no Arduino.
//
// Threading contract: every method here is called from the brain task only, and must
// return immediately. Implementations store a target / enqueue a request and let their
// own task do the work. Nothing here may block, delay or wait.
#include "types.h"

namespace troll {

struct IFace {
  virtual ~IFace() {}
  virtual void setExpression(Expression e, uint16_t transitionMs = 250) = 0;
  virtual Expression expression() const = 0;
  // Pupil direction, -1..1 each (x: left..right from the robot's point of view, y: up..down).
  virtual void lookAt(float x, float y, uint16_t ms = 300) = 0;
  virtual void blink() = 0;
  virtual void setScreen(bool on) = 0;             // false = pitch black ("dead", "sleep")
  virtual void flash(uint16_t ms = 120) = 0;       // white flash (scream)
  virtual void showText(const char* utf8, uint16_t ms) = 0;   // small overlay (debug / caption)
  virtual void setIdle(bool on) = 0;               // random glances + breathing when true
};

struct IMotion {
  virtual ~IMotion() {}
  // Wheels. -1..1 per side. Safety (cliff / lifted / flipped) is enforced inside.
  virtual void drive(float left, float right) = 0;
  virtual void stop() = 0;
  virtual bool startManeuver(Maneuver m, float param = 0) = 0;
  virtual ManeuverState maneuverState() const = 0;
  virtual void cancelManeuver() = 0;
  // Servos. Angles are logical: head -1..1 (left..right), paw 0..1 (retracted..extended),
  // jaw 0..1, ears 0..1 (down..up), tail -1..1.
  virtual void head(float pos, uint16_t ms = 400) = 0;
  virtual void paw(float pos, uint16_t ms = 300) = 0;
  virtual void jaw(float pos, uint16_t ms = 150) = 0;
  virtual void ears(float left, float right, uint16_t ms = 300) = 0;
  virtual void tail(float pos, uint16_t ms = 300) = 0;
  virtual void gesture(Gesture g) = 0;
  virtual bool gestureBusy() const = 0;
  virtual void relax() = 0;                        // neutral pose, then detach servos
  // Where the owner is, in absolute heading degrees (0 = boot orientation). Set by the brain.
  virtual void setOwnerHeading(float deg) = 0;
};

struct IAudio {
  virtual ~IAudio() {}
  virtual void play(Sound s, bool interrupt = false) = 0;
  virtual void tone(uint16_t hz, uint16_t ms) = 0;        // buzzer, queued
  virtual void stop() = 0;
  virtual bool busy() const = 0;
  virtual void setVolume(float v) = 0;                    // 0..1, speaker only
};

struct IComms {
  virtual ~IComms() {}
  virtual bool timeValid() const = 0;                     // NTP synced
  virtual uint8_t localHour() const = 0;                  // 0..23, only meaningful if timeValid()
  virtual bool wifiUp() const = 0;
  // Seconds until the next 1 January 00:00 local time, or -1 when the clock is not valid.
  virtual int32_t secondsToNewYear() const { return -1; }
};

struct IStore {
  virtual ~IStore() {}
  virtual float   getF(const char* key, float def) = 0;   // key ≤ 15 chars (NVS limit)
  virtual void    putF(const char* key, float v) = 0;
  virtual int32_t getI(const char* key, int32_t def) = 0;
  virtual void    putI(const char* key, int32_t v) = 0;
};

struct IPower {
  virtual ~IPower() {}
  virtual void requestDeepSleep(uint32_t wakeAfterMs) = 0;   // honoured by main after the brain tick
};

// Log sink for the brain: one finished line without the newline ("[BRAIN] state idle -> prank").
// Must return at once (the robot queues the line, the host tests store it). Null = no logging.
using LogFn = void (*)(const char* line);

// Everything the brain and the pranks can touch.
struct IRobot {
  IFace&   face;
  IMotion& motion;
  IAudio&  audio;
  IComms&  comms;
  IStore&  store;
  IPower&  power;
  LogFn    log = nullptr;
};

}  // namespace troll
