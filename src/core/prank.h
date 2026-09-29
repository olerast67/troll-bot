#pragma once
// Troll Bot — prank plugin interface. Every prank is one class in src/pranks/.
// Pure C++: pranks are compiled for the host tests too. Use c.rng, c.now and the
// IRobot interfaces only — no Arduino calls, no delay(), no statics that leak between runs.
#include "types.h"
#include "robot_api.h"

namespace troll {

struct Ctx {
  const SensorSnapshot& s;
  Mood&      mood;
  Settings&  cfg;
  IRobot&    r;
  Rng&       rng;
  uint32_t   now;            // ms
  bool       ownerHere;      // radar sees somebody (or a fallback: touched recently)
  float      ownerHeading;   // absolute deg, 0 = boot orientation
  bool       quietHours;
  bool       filmMode;       // web panel is driving; be quick, skip long waits
};

class Prank {
 public:
  virtual ~Prank() {}

  // Identity. name() is the NVS key and the web API id: ≤ 15 chars, [a-z0-9_].
  virtual const char* name() const = 0;
  virtual const char* title() const = 0;          // Russian, for the web panel

  // Requirements.
  virtual uint8_t minToxicity() const { return 1; }
  virtual bool needsOwner() const { return true; }
  virtual bool needsWheels() const { return false; }
  virtual bool needsHid() const { return false; }
  virtual bool needsTelegram() const { return false; }
  virtual bool makesNoise() const { return true; }   // blocked in quiet hours
  // A prank that mostly waits and leaves the body free: light reflexes and idle fidgets keep
  // running on top of it (smoke_det, echo, ...). Every other prank owns the body.
  virtual bool background() const { return false; }
  virtual uint32_t cooldownMs() const { return 15u * 60u * 1000u; }
  virtual uint32_t reactionWindowMs() const { return 20000; }   // how long we watch for a reaction

  // Desire to run now, ≥ 0. 0 = not now. Called every scheduling tick; keep it cheap.
  virtual float score(const Ctx& c) const = 0;

  // Lifecycle. start() then update() at 50 Hz until it returns false.
  virtual void start(Ctx& c) = 0;
  virtual bool update(Ctx& c) = 0;
  // Called when a reflex or a safety layer pre-empts the prank. Leave the body in a sane state.
  virtual void abort(Ctx& c) { (void)c; }

  // Bookkeeping, owned by the brain.
  uint32_t lastRun   = 0;
  float    learned   = 0.5f;   // how much this annoys this particular owner, 0..1
  uint16_t runs      = 0;
  uint16_t reactions = 0;
};

// Small helper for time-based prank state machines.
struct Timer {
  uint32_t at = 0;
  void set(uint32_t now, uint32_t ms) { at = now + ms; }
  bool due(uint32_t now) const { return (int32_t)(now - at) >= 0; }
};

}  // namespace troll
