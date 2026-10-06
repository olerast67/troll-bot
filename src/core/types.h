#pragma once
// Troll Bot — shared plain-C++ types. No Arduino, no FreeRTOS here: this header is
// compiled for the robot and for the host test build alike.
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "../config.h"   // HAS_* build-variant flags (plain macros, no Arduino)

namespace troll {

// ------------------------------------------------------------ events (sensor edges → brain)
enum class Ev : uint8_t {
  None = 0,
  // touch pads
  TouchHead, TouchHeadRelease, TouchBack, TouchBackRelease, TouchNose, TouchNoseRelease,
  TouchHeadLong,            // head pad held longer than TOUCH_LONG_MS
  // handling
  Shake, FreeFall, Landed, Flipped, Upright, Lifted, PutDown, Bumped,
  // cliff
  CliffFront, CliffRear, CliffClear,
  // sound (arg = envelope)
  Clap, Loud, Talking, Silence,
  // owner and objects (arg = distance, cm for radar / mm for ToF)
  OwnerArrived, OwnerLeft, OwnerNear, OwnerFar, OwnerLeaningIn, OwnerLeanedBack,
  ObjectAhead, ObjectGone,
  // fake power button
  FakeButton, FakeButtonLong,
  // power
  BatteryLow, BatteryCritical, ChargerConnected, ChargerRemoved,
  // connectivity
  WifiUp, WifiDown, TimeSynced,
  // misc
  Tick1s,
  _Count
};

struct Event {
  Ev       type = Ev::None;
  int32_t  arg  = 0;
  uint32_t t    = 0;        // ms
};

// ------------------------------------------------------------ commands (web panel / test → brain)
enum class CmdId : uint8_t {
  None = 0,
  ForcePrank,     // text = prank name
  StopPrank,
  Sleep,
  Wake,
  ResetMood,
  ResetLearning,
  FilmMode,       // arg = 0/1
  Say,            // text = sound name (see Sound)
  Express,        // arg = Expression
  Gesture,        // arg = Gesture
  Maneuver,       // arg = Maneuver, text = optional numeric parameter
  Provoke,        // arg = Ev — inject a fake event
  Pause,          // arg = 1 pause / 0 resume: no pranks, no reflexes, no idle (self-test, bring-up)
};

struct Command {
  CmdId    id = CmdId::None;
  int32_t  arg = 0;
  char     text[24] = {0};
};

// ------------------------------------------------------------ face
enum class Expression : uint8_t {
  Neutral = 0,
  Sleepy,      // half-closed
  Asleep,      // closed, slow breathing
  Bored,       // flat lids, looking sideways
  Smug,        // narrow, one brow up
  Scheming,    // narrowed, quick glances at the owner
  Evil,        // wide grin, brows down
  Angry,
  Offended,    // looking away, brows up
  Innocent,    // huge round eyes
  Surprised,
  Scared,
  Dizzy,       // spirals
  Dead,        // X X
  Sad,
  Suspicious,  // side-eye
  Mocking,     // one eye rolled up, tongue
  Pleased,
  _Count
};

// ------------------------------------------------------------ motion
enum class Gesture : uint8_t {
  None = 0,
  LookAtOwner,   // head to the owner's heading, ears perked
  LookAway,      // head 60° away from the owner, ears back
  HeadShake,     // "no-no"
  Nod,
  Squirm,        // small random head/ear/tail fidget (idle)
  PawWindup,     // paw slowly 15° back — the "I'm about to do it" beat
  PawSwipe,      // fast sweep outwards, pushes the object
  PawTap,        // two quick taps
  PawRetract,
  Bite,          // jaw open → snap
  Yap,           // jaw flapping ("bla bla bla")
  EarsBack,
  EarsUp,
  EarsPerk,      // quick wiggle
  TailWag,
  TailDroop,
  TailFlick,
  Flail,         // all servos thrashing (turtle on its back)
  Shiver,
  Nap,           // head down, ears down, tail down
  Wake,          // stretch
  Bow,
  Relax,         // everything to neutral, then detach
  _Count
};

enum class Maneuver : uint8_t {
  None = 0,
  Stop,
  Forward,          // param = cm
  Backward,         // param = cm
  Turn,             // param = degrees, + = right (clockwise from above), gyro-based
  TurnToHeading,    // param = absolute heading in degrees (0 = where the owner sat at boot)
  GoToEdge,         // creep forward until a front cliff sensor fires, back off 2 cm
  AlignEdgeRight,   // rotate so the desk edge is on the right (paw) side
  FollowEdge,       // drive along the edge (edge on the right) until ObjectAhead or timeout
  EdgePeek,         // face the edge, hang the nose over it, hold
  Dodge,            // quick 5 cm back + small random turn
  Wiggle,           // motors back-and-forth at 30 ms — "phone vibrating" / wheels in the air
  Wander,           // random short legs with cliff safety, param = seconds
  _Count
};

enum class ManeuverState : uint8_t { Idle = 0, Running, Done, Failed };

// ------------------------------------------------------------ audio
// Buzzer-only sounds come first; the speaker plays /sounds/<name>.wav when present
// and falls back to a buzzer imitation when the file or the speaker is missing.
enum class Sound : uint8_t {
  None = 0,
  Beep,            // 3 kHz, 60 ms
  ChirpUp,
  ChirpDown,
  SmokeDetector,   // one 3.2 kHz 50 ms chirp — the dying-battery smoke alarm
  Alarm,
  Tick,
  Purr,            // low buzz
  Raspberry,       // "pfff"
  // wav-backed
  Scream,
  Hehe,
  EvilLaugh,
  Snort,
  Sigh,
  Yawn,
  Growl,
  Notification,    // phone "ding"
  SadTrombone,
  Fart,
  Static,
  BlaBla,          // mocking speech
  Meow,
  Jingle,          // New Year pack: four bars of sleigh bells
  _Count
};

const char* soundName(Sound s);     // "scream" → used for /sounds/scream.wav and the web panel
Sound soundFromName(const char* n);

// Names for the logs and the serial console ("TouchHead", "look_at_owner", "go_to_edge").
// The *FromName lookups ignore case and '_', '-', ' '; they return -1 for an unknown name.
const char* eventName(Ev e);
const char* gestureName(Gesture g);
const char* maneuverName(Maneuver m);
int gestureFromName(const char* n);
int maneuverFromName(const char* n);
int expressionFromName(const char* n);

// ------------------------------------------------------------ brain state
enum class State : uint8_t {
  Boot = 0,
  Sleep,
  Idle,
  Scheming,     // the beat before a prank: squint, hehe
  Prank,
  Reflex,       // reacting to a touch/shake/etc.
  Held,         // lifted off the desk
  Falling,
  Dead,         // after a fall, until touched
  Offended,     // sulking after shake / put down
  LowBattery,
  _Count
};

const char* stateName(State s);
const char* expressionName(Expression e);

// ------------------------------------------------------------ mood
// Four 0..100 dials. Boredom drives pranks, grudge drives revenge, boldness scales
// with successful pranks, fatigue is the rest after a big one.
struct Mood {
  float boredom  = 20;
  float grudge   = 0;
  float boldness = 50;
  float fatigue  = 0;

  void clamp() {
    auto c = [](float& v) { if (v < 0) v = 0; if (v > 100) v = 100; };
    c(boredom); c(grudge); c(boldness); c(fatigue);
  }
};

// ------------------------------------------------------------ settings (persisted in NVS)
struct Settings {
  uint8_t  toxicity = 2;            // 0 harmless (no pranks), 1 mild, 2 normal, 3 full troll
  bool     quietEnabled = true;
  uint8_t  quietFrom = 23;          // hour, local time
  uint8_t  quietTo = 8;
  bool     soundEnabled = true;
  float    volume = 0.6f;           // 0..1 speaker
  bool     wheelsEnabled = HAS_WHEELS != 0;   // false = no chassis, skip driving pranks (always false in Lite)
  bool     filmMode = false;        // no cooldowns, no honeymoon, no quiet hours
  uint16_t honeymoonMin = 15;       // nice for this long after boot
  uint16_t sleepAfterMin = 20;      // owner absent → sleep
  uint16_t deepSleepAfterMin = 180; // owner absent → deep sleep (0 = never)
  uint16_t cliffThreshold[3] = {0, 0, 0};   // 0 = auto-calibrate at boot
  uint16_t touchThresholdPct = 130;
  int8_t   tzOffsetHours = 3;       // for quiet hours; NTP gives UTC
  char     hostname[32]  = "troll";
  char     wifiSsid[33]  = "";
  char     wifiPass[65]  = "";
  // Appended in 0.2 (the NVS blob is append-only, see web/settings_store.cpp).
  bool     packNewYear = false;     // New Year pack: Jingle, the hat over the eyes, the `gift` prank
};

// ------------------------------------------------------------ fused sensor snapshot (100 Hz)
struct SensorSnapshot {
  // IMU
  float    ax = 0, ay = 0, az = 1;       // g, robot frame: x forward, y left, z up
  float    gx = 0, gy = 0, gz = 0;       // deg/s
  float    heading = 0;                  // integrated yaw, deg, 0 = boot orientation (facing owner)
  float    pitch = 0, roll = 0;          // deg
  bool     still = true;                 // not moving, not shaken
  bool     freeFall = false;
  bool     flipped = false;
  bool     lifted = false;               // all cliff sensors see void, no free-fall
  bool     shaking = false;
  // front ToF
  uint16_t tofMm = 8190;                 // 8190 = nothing in range
  bool     objectAhead = false;
  // cliff: FL, FR, REAR
  bool     cliff[3] = {false, false, false};
  uint16_t cliffRaw[3] = {0, 0, 0};
  // touch: HEAD, BACK, NOSE
  bool     touch[3] = {false, false, false};
  uint32_t touchSince[3] = {0, 0, 0};    // ms timestamp of press, 0 if not pressed
  uint32_t touchRaw[3] = {0, 0, 0};
  // microphone
  uint16_t micEnvelope = 0;              // smoothed peak-to-peak
  uint16_t micPeak = 0;                  // last burst
  bool     talking = false;
  // radar
  bool     radarOk = false;
  bool     ownerPresent = false;
  bool     ownerMoving = false;
  uint16_t ownerDistCm = 0;
  uint8_t  ownerEnergy = 0;
  // power
  float    vbat = 4.0f;
  uint8_t  battPct = 100;
  bool     charging = false;
  // controls
  bool     fakeButton = false;
  // motion feedback (written by the motion task so the brain knows)
  bool     motorsBusy = false;
  uint32_t t = 0;
};

// ------------------------------------------------------------ telemetry for the web panel
struct PrankStat {
  char     name[16] = {0};
  char     title[32] = {0};
  float    learned = 0.5f;
  uint16_t runs = 0;
  uint16_t reactions = 0;
  uint32_t lastRun = 0;
  bool     available = false;     // allowed by toxicity/wheels right now
  bool     wheels = false;        // the prank drives: refused while the wheels are switched off
};

struct Telemetry {
  State      state = State::Boot;
  Mood       mood;
  char       currentPrank[16] = {0};
  uint32_t   nextPrankInMs = 0;
  uint32_t   uptimeMs = 0;
  bool       ownerHere = false;
  bool       quietHours = false;
  bool       honeymoon = false;
  bool       paused = false;        // CmdId::Pause: the brain leaves the body alone
  uint8_t    prankCount = 0;
  PrankStat  pranks[24];
};

// ------------------------------------------------------------ random
// Injected source: esp_random() on the robot, a deterministic xorshift in tests.
struct Rng {
  uint32_t (*next)() = nullptr;

  uint32_t u32() { return next ? next() : 0; }
  float    unit() { return (float)(u32() >> 8) * (1.0f / 16777216.0f); }   // [0, 1)
  bool     chance(float p) { return unit() < p; }
  int32_t  range(int32_t lo, int32_t hi) {                                   // inclusive
    if (hi <= lo) return lo;
    return lo + (int32_t)(u32() % (uint32_t)(hi - lo + 1));
  }
  float    between(float lo, float hi) { return lo + unit() * (hi - lo); }
  // Exponentially distributed wait: unpredictable, never learnable by the owner.
  uint32_t expo(uint32_t meanMs) {
    float u = unit();
    if (u > 0.999f) u = 0.999f;
    return (uint32_t)(-logf(1.0f - u) * (float)meanMs);
  }
};

// ------------------------------------------------------------ helpers
// Loop-free on purpose: a huge or non-finite input must not hang a 50 Hz task.
inline float wrapDeg(float d) {
  if (d >= -180.f && d <= 180.f) return d;
  d = fmodf(d + 180.f, 360.f);
  if (!(d == d)) return 0.f;          // NaN / infinity in
  if (d < 0.f) d += 360.f;
  return d - 180.f;
}
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline uint32_t elapsed(uint32_t now, uint32_t since) { return now - since; }   // wraps correctly

}  // namespace troll
