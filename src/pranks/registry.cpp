// Troll Bot — registers every prank with the brain. Static storage: the brain keeps raw
// pointers and the objects must outlive it. To add a prank: declare it in pranks.h,
// implement it in its own file, add one line here.
#include "pranks/registry.h"
#include "pranks/pranks.h"

namespace troll {

namespace {
CatMugPrank     s_catMug;
SmokeDetPrank   s_smokeDet;
NearRhythmPrank s_nearRhythm;
PhoneVibPrank   s_phoneVib;
PlayDeadPrank   s_playDead;
EdgePeekPrank   s_edgePeek;
StarePrank      s_stare;
DodgePrank      s_dodge;
EchoPrank       s_echo;
MimicPrank      s_mimic;
FakeNotifPrank  s_fakeNotif;
SneakPrank      s_sneak;
CapsLockPrank   s_capsLock;
TelegramPrank   s_telegram;
NoOffPrank      s_noOff;

Prank* const s_all[] = {
  &s_catMug, &s_smokeDet, &s_nearRhythm, &s_phoneVib, &s_playDead, &s_edgePeek, &s_stare,
  &s_dodge,  &s_echo,     &s_mimic,      &s_fakeNotif, &s_sneak,   &s_capsLock, &s_telegram,
  &s_noOff,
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
