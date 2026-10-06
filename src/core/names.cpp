// Troll Bot — human-readable names for the shared enums. Pure C++ (host build too).
// The tables are positional: they must stay in sync with the enums in types.h, which the
// static_asserts below enforce on _Count.
#include <stddef.h>
#include "types.h"

namespace troll {

namespace {

const char* const kSoundNames[] = {
    "none",
    "beep",
    "chirp_up",
    "chirp_down",
    "smoke_detector",
    "alarm",
    "tick",
    "purr",
    "raspberry",
    "scream",
    "hehe",
    "evil_laugh",
    "snort",
    "sigh",
    "yawn",
    "growl",
    "notification",
    "sad_trombone",
    "fart",
    "static",
    "bla_bla",
    "meow",
    "jingle",
};
static_assert(sizeof(kSoundNames) / sizeof(kSoundNames[0]) == (size_t)Sound::_Count,
              "kSoundNames is out of sync with enum Sound");

const char* const kStateNames[] = {
    "boot",
    "sleep",
    "idle",
    "scheming",
    "prank",
    "reflex",
    "held",
    "falling",
    "dead",
    "offended",
    "low_battery",
};
static_assert(sizeof(kStateNames) / sizeof(kStateNames[0]) == (size_t)State::_Count,
              "kStateNames is out of sync with enum State");

const char* const kExpressionNames[] = {
    "neutral",
    "sleepy",
    "asleep",
    "bored",
    "smug",
    "scheming",
    "evil",
    "angry",
    "offended",
    "innocent",
    "surprised",
    "scared",
    "dizzy",
    "dead",
    "sad",
    "suspicious",
    "mocking",
    "pleased",
};
static_assert(sizeof(kExpressionNames) / sizeof(kExpressionNames[0]) == (size_t)Expression::_Count,
              "kExpressionNames is out of sync with enum Expression");

const char* const kEventNames[] = {
    "None",
    "TouchHead", "TouchHeadRelease", "TouchBack", "TouchBackRelease", "TouchNose", "TouchNoseRelease",
    "TouchHeadLong",
    "Shake", "FreeFall", "Landed", "Flipped", "Upright", "Lifted", "PutDown", "Bumped",
    "CliffFront", "CliffRear", "CliffClear",
    "Clap", "Loud", "Talking", "Silence",
    "OwnerArrived", "OwnerLeft", "OwnerNear", "OwnerFar", "OwnerLeaningIn", "OwnerLeanedBack",
    "ObjectAhead", "ObjectGone",
    "FakeButton", "FakeButtonLong",
    "BatteryLow", "BatteryCritical", "ChargerConnected", "ChargerRemoved",
    "WifiUp", "WifiDown", "TimeSynced",
    "Tick1s",
};
static_assert(sizeof(kEventNames) / sizeof(kEventNames[0]) == (size_t)Ev::_Count,
              "kEventNames is out of sync with enum Ev");

const char* const kGestureNames[] = {
    "none",
    "look_at_owner", "look_away", "head_shake", "nod", "squirm",
    "paw_windup", "paw_swipe", "paw_tap", "paw_retract",
    "bite", "yap",
    "ears_back", "ears_up", "ears_perk",
    "tail_wag", "tail_droop", "tail_flick",
    "flail", "shiver", "nap", "wake", "bow", "relax",
};
static_assert(sizeof(kGestureNames) / sizeof(kGestureNames[0]) == (size_t)Gesture::_Count,
              "kGestureNames is out of sync with enum Gesture");

const char* const kManeuverNames[] = {
    "none",
    "stop", "forward", "backward", "turn", "turn_to_heading",
    "go_to_edge", "align_edge_right", "follow_edge", "edge_peek",
    "dodge", "wiggle", "wander",
};
static_assert(sizeof(kManeuverNames) / sizeof(kManeuverNames[0]) == (size_t)Maneuver::_Count,
              "kManeuverNames is out of sync with enum Maneuver");

inline char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
inline bool separator(char c) { return c == '_' || c == '-' || c == ' '; }

// Case-insensitive comparison that also ignores '_', '-' and ' ', so "ChirpUp", "chirp_up"
// and "chirp-up" all name the same sound.
bool looseEquals(const char* a, const char* b) {
  for (;;) {
    while (*a && separator(*a)) ++a;
    while (*b && separator(*b)) ++b;
    if (!*a || !*b) return *a == *b;
    if (lower(*a) != lower(*b)) return false;
    ++a;
    ++b;
  }
}

int indexOf(const char* n, const char* const* table, size_t count) {
  if (!n || !*n) return -1;
  for (size_t i = 0; i < count; ++i) {
    if (looseEquals(n, table[i])) return (int)i;
  }
  return -1;
}

}  // namespace

const char* soundName(Sound s) {
  const size_t i = (size_t)s;
  return i < (size_t)Sound::_Count ? kSoundNames[i] : kSoundNames[0];
}

Sound soundFromName(const char* n) {
  if (!n || !*n) return Sound::None;
  for (size_t i = 1; i < (size_t)Sound::_Count; ++i) {
    if (looseEquals(n, kSoundNames[i])) return (Sound)i;
  }
  return Sound::None;
}

const char* stateName(State s) {
  const size_t i = (size_t)s;
  return i < (size_t)State::_Count ? kStateNames[i] : "?";
}

const char* expressionName(Expression e) {
  const size_t i = (size_t)e;
  return i < (size_t)Expression::_Count ? kExpressionNames[i] : "?";
}

const char* eventName(Ev e) {
  const size_t i = (size_t)e;
  return i < (size_t)Ev::_Count ? kEventNames[i] : "?";
}

const char* gestureName(Gesture g) {
  const size_t i = (size_t)g;
  return i < (size_t)Gesture::_Count ? kGestureNames[i] : "?";
}

const char* maneuverName(Maneuver m) {
  const size_t i = (size_t)m;
  return i < (size_t)Maneuver::_Count ? kManeuverNames[i] : "?";
}

int gestureFromName(const char* n) {
  return indexOf(n, kGestureNames, (size_t)Gesture::_Count);
}

int maneuverFromName(const char* n) {
  return indexOf(n, kManeuverNames, (size_t)Maneuver::_Count);
}

int expressionFromName(const char* n) {
  return indexOf(n, kExpressionNames, (size_t)Expression::_Count);
}

}  // namespace troll
