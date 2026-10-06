// Troll Bot — registers every prank with the brain. Static storage: the brain keeps raw
// pointers and the objects must outlive it. To add a prank: declare it in pranks.h,
// implement it in its own file, add one line here.
//
// Build variants: the pranks that need the chassis exist only with HAS_WHEELS (config.h), so
// the Lite panel and telemetry list only what the Lite robot can do. 17 pranks on Full, 14
// on Lite (test_pranks checks the count).
#include "pranks/registry.h"
#include "pranks/pranks.h"

namespace troll {

namespace {
#if HAS_WHEELS
CatMugPrank     s_catMug;
EdgePeekPrank   s_edgePeek;
SneakPrank      s_sneak;
#endif
SmokeDetPrank   s_smokeDet;
NearRhythmPrank s_nearRhythm;
PhoneVibPrank   s_phoneVib;
PlayDeadPrank   s_playDead;
StarePrank      s_stare;
DodgePrank      s_dodge;
EchoPrank       s_echo;
MimicPrank      s_mimic;
FakeNotifPrank  s_fakeNotif;
NoOffPrank      s_noOff;
ClockPrank      s_clock;
WhisperPrank    s_whisper;
JudgePrank      s_judge;
GiftPrank       s_gift;

Prank* const s_all[] = {
#if HAS_WHEELS
  &s_catMug,
#endif
  &s_smokeDet, &s_nearRhythm, &s_phoneVib, &s_playDead,
#if HAS_WHEELS
  &s_edgePeek,
#endif
  &s_stare, &s_dodge, &s_echo, &s_mimic, &s_fakeNotif,
#if HAS_WHEELS
  &s_sneak,
#endif
  &s_noOff, &s_clock, &s_whisper, &s_judge, &s_gift,
};
}  // namespace

uint8_t registerAllPranks(Brain& brain) {
  uint8_t n = 0;
  for (Prank* p : s_all) {
    if (brain.addPrank(p)) ++n;
  }
  return n;
}

}  // namespace troll
