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

}  // namespace troll
