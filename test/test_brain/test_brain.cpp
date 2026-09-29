// Troll Bot — host unit tests for the brain (PlatformIO Unity, `pio test -e native`).
// A Sim drives Brain exactly like brainTask does: events, a 50 Hz-ish tick with a snapshot,
// and Tick1s once per simulated second. The body is the recording mock from mock_robot.h.
#include <unity.h>
#include <string.h>
#include "core/brain.h"
#include "mock_robot.h"

using namespace troll;
using namespace troll::test;

namespace {

constexpr uint32_t kMin = 60u * 1000u;

struct Sim {
  MockRobot      rob;
  Settings       cfg;
  Rng            rng;
  Brain          brain;
  SensorSnapshot snap;
  uint32_t       now = 1000;
  uint32_t       lastSec = 1000;

  Sim() : brain(rob.api, cfg, rng) {
    TestRng::seed(0xC0FFEEu);
    rng.next = TestRng::next;
    cfg.honeymoonMin = 0;      // most tests want pranks possible right away
    cfg.toxicity = 2;
  }
  void ownerPresent(bool on) {
    snap.radarOk = true;
    snap.ownerPresent = on;
  }
  void begin() {
    brain.begin(now);
    tick();
  }
  void tick() {
    snap.t = now;
    brain.tick(snap, now);
  }
  void post(Ev type, int32_t arg = 0) {
    Event e;
    e.type = type;
    e.arg = arg;
    e.t = now;
    brain.onEvent(e, now);
  }
  // Advance simulated time in `step` ms ticks, posting Tick1s every second like brainTask.
  void advance(uint32_t ms, uint32_t step = 100) {
    const uint32_t end = now + ms;
    while ((int32_t)(end - now) > 0) {
      const uint32_t left = end - now;
      now += left < step ? left : step;
      if (now - lastSec >= 1000) {
        lastSec = now;
        post(Ev::Tick1s);
      }
      tick();
    }
  }
  Telemetry& telemetry() {
    static Telemetry t;
    brain.telemetry(t, now);
    return t;
  }
  int stateInt() const { return (int)brain.state(); }
};

Sim*      sim = nullptr;
FakePrank fakeA("fake");
FakePrank fakeB("silent");

}  // namespace

#define ASSERT_STATE(expected) TEST_ASSERT_EQUAL_INT((int)(expected), sim->stateInt())

extern "C" {
void setUp(void) {
  fakeA = FakePrank("fake");
  fakeB = FakePrank("silent");
  sim = new Sim();
}
void tearDown(void) {
  delete sim;
  sim = nullptr;
}
}

// ---------------------------------------------------------------- honeymoon

static void test_honeymoon_blocks_pranks(void) {
  sim->cfg.honeymoonMin = 15;
  sim->ownerPresent(true);
  sim->brain.addPrank(&fakeA);
  sim->begin();

  sim->advance(14 * kMin, 200);
  TEST_ASSERT_EQUAL_INT(0, fakeA.starts);
  TEST_ASSERT_TRUE(sim->telemetry().honeymoon);

  sim->advance(180 * kMin, 200);
  TEST_ASSERT_TRUE(fakeA.starts >= 1);
  TEST_ASSERT_FALSE(sim->telemetry().honeymoon);
}

// ---------------------------------------------------------------- scheduling

static void test_scheduling_eventually_starts_prank(void) {
  sim->ownerPresent(true);
  sim->brain.addPrank(&fakeA);
  sim->begin();

  uint32_t waited = 0;
  while (fakeA.starts == 0 && waited < 180 * kMin) {
    sim->advance(1000);
    waited += 1000;
  }
  TEST_ASSERT_TRUE(fakeA.starts >= 1);
  TEST_ASSERT_TRUE(fakeA.lastOwnerHere);
  // Never instantly: the exponential wait has a floor, and every prank has a Scheming beat.
  TEST_ASSERT_TRUE(fakeA.lastStartAt >= 1000 + 15000);
  TEST_ASSERT_TRUE(sim->rob.face.saw(Expression::Scheming) >= 1);
  TEST_ASSERT_TRUE(sim->rob.motion.saw(Gesture::LookAtOwner) >= 1);
}

static void test_toxicity_zero_never_pranks(void) {
  sim->cfg.toxicity = 0;
  sim->ownerPresent(true);
  fakeA.scoreValue = 5.0f;
  sim->brain.addPrank(&fakeA);
  sim->begin();

  sim->advance(180 * kMin, 500);
  TEST_ASSERT_EQUAL_INT(0, fakeA.starts);
  Telemetry& t = sim->telemetry();
  TEST_ASSERT_EQUAL_UINT32(0, t.nextPrankInMs);
  TEST_ASSERT_EQUAL_INT(1, t.prankCount);
  TEST_ASSERT_FALSE(t.pranks[0].available);
}

static void test_quiet_hours_block_noisy_pranks(void) {
  sim->rob.comms.timeOk = true;
  sim->rob.comms.hour = 23;
  sim->cfg.quietEnabled = true;
  sim->cfg.quietFrom = 23;
  sim->cfg.quietTo = 8;
  sim->ownerPresent(true);
  fakeB.noise = false;
  sim->brain.addPrank(&fakeA);   // noisy
  sim->brain.addPrank(&fakeB);   // silent
  sim->begin();
  TEST_ASSERT_TRUE(sim->brain.quietHours());

  sim->advance(180 * kMin, 200);
  TEST_ASSERT_EQUAL_INT(0, fakeA.starts);
  TEST_ASSERT_TRUE(fakeB.starts >= 1);
  Telemetry& t = sim->telemetry();
  TEST_ASSERT_TRUE(t.quietHours);
  TEST_ASSERT_EQUAL_STRING("fake", t.pranks[0].name);
  TEST_ASSERT_FALSE(t.pranks[0].available);
  TEST_ASSERT_TRUE(t.pranks[1].available);

  // Without valid time the quiet hours are off.
  sim->rob.comms.timeOk = false;
  sim->advance(2000);
  TEST_ASSERT_FALSE(sim->brain.quietHours());
}

static void test_force_prank_ignores_cooldown(void) {
  sim->cfg.toxicity = 0;
  fakeA.cooldown = 60 * kMin;
  sim->brain.addPrank(&fakeA);
  sim->begin();

  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  TEST_ASSERT_EQUAL_STRING("fake", sim->brain.currentPrankName());
  sim->advance(500);
  TEST_ASSERT_EQUAL_INT(1, fakeA.starts);
  ASSERT_STATE(State::Idle);

  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  TEST_ASSERT_EQUAL_INT(2, fakeA.starts);
  ASSERT_STATE(State::Prank);
  TEST_ASSERT_FALSE(sim->brain.forcePrank("nope", sim->now));

  // The scheduler, on the other hand, honours the cooldown.
  sim->cfg.toxicity = 2;
  sim->ownerPresent(true);
  sim->advance(30 * kMin, 200);
  TEST_ASSERT_EQUAL_INT(2, fakeA.starts);
  sim->advance(90 * kMin, 200);
  TEST_ASSERT_TRUE(fakeA.starts >= 3);
}

// ---------------------------------------------------------------- learning

static void test_learned_goes_up_after_reaction(void) {
  sim->cfg.toxicity = 0;               // no scheduled pranks interfere
  sim->brain.addPrank(&fakeA);
  sim->begin();

  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  ASSERT_STATE(State::Prank);
  sim->advance(200);                   // the fake finishes on its first update
  ASSERT_STATE(State::Idle);
  sim->post(Ev::TouchHead);            // reaction inside the window
  sim->advance(25000);

  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.575f, fakeA.learned);
  TEST_ASSERT_EQUAL_INT(1, fakeA.runs);
  TEST_ASSERT_EQUAL_INT(1, fakeA.reactions);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.575f, sim->rob.store.getF("fake", 0));
  TEST_ASSERT_EQUAL_INT(1, sim->rob.store.getI("fake_n", 0));
}

static void test_learned_goes_down_without_reaction(void) {
  sim->cfg.toxicity = 0;
  sim->brain.addPrank(&fakeA);
  sim->begin();

  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  sim->advance(25000);

  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.425f, fakeA.learned);
  TEST_ASSERT_EQUAL_INT(1, fakeA.runs);
  TEST_ASSERT_EQUAL_INT(0, fakeA.reactions);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.425f, sim->rob.store.getF("fake", 0));
}

static void test_save_and_restore_learning(void) {
  sim->cfg.toxicity = 0;
  sim->brain.addPrank(&fakeA);
  sim->begin();
  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  sim->advance(200);
  sim->post(Ev::TouchHead);
  sim->advance(25000);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.575f, fakeA.learned);

  sim->brain.mood().grudge = 42;
  sim->brain.save();
  TEST_ASSERT_TRUE(sim->rob.store.has("fake"));
  TEST_ASSERT_TRUE(sim->rob.store.has("fake_n"));
  TEST_ASSERT_TRUE(sim->rob.store.has("m_grudge"));

  // A fresh brain (reboot) over the same store.
  Sim s2;
  s2.rob.store = sim->rob.store;
  FakePrank again("fake");
  s2.brain.addPrank(&again);
  s2.begin();
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.575f, again.learned);
  TEST_ASSERT_EQUAL_INT(1, again.runs);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 42.f, s2.brain.mood().grudge);
}

// ---------------------------------------------------------------- safety

static void test_freefall_scream_landed_dead_touch_recovers(void) {
  sim->begin();
  sim->rob.resetCalls();

  sim->post(Ev::FreeFall);
  ASSERT_STATE(State::Falling);
  TEST_ASSERT_EQUAL_INT((int)Sound::Scream, (int)sim->rob.audio.lastSound);
  TEST_ASSERT_TRUE(sim->rob.audio.lastInterrupt);
  TEST_ASSERT_EQUAL_INT((int)Expression::Scared, (int)sim->rob.face.last);
  TEST_ASSERT_TRUE(sim->rob.face.flashes >= 1);
  TEST_ASSERT_TRUE(sim->rob.motion.stops >= 1);

  sim->post(Ev::Landed);
  ASSERT_STATE(State::Dead);
  TEST_ASSERT_EQUAL_INT((int)Expression::Dead, (int)sim->rob.face.last);
  TEST_ASSERT_TRUE(sim->rob.motion.relaxes >= 1);

  sim->advance(1500);
  ASSERT_STATE(State::Dead);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.audio.saw(Sound::SadTrombone));

  sim->post(Ev::TouchHead);            // any touch leaves Dead
  TEST_ASSERT_TRUE(sim->brain.state() != State::Dead);
  TEST_ASSERT_EQUAL_INT((int)Expression::Dizzy, (int)sim->rob.face.last);
  TEST_ASSERT_TRUE(sim->rob.motion.saw(Gesture::HeadShake) >= 1);

  sim->advance(2500);
  ASSERT_STATE(State::Idle);
  TEST_ASSERT_EQUAL_INT((int)Expression::Neutral, (int)sim->rob.face.last);
}

static void test_dead_times_out_after_a_minute(void) {
  sim->begin();
  sim->post(Ev::FreeFall);
  sim->post(Ev::Landed);
  sim->advance(59 * 1000);
  ASSERT_STATE(State::Dead);
  sim->advance(4000);
  TEST_ASSERT_TRUE(sim->brain.state() != State::Dead);
}

static void test_freefall_aborts_running_prank(void) {
  sim->cfg.toxicity = 0;
  fakeA.ticksToRun = 100000;
  sim->brain.addPrank(&fakeA);
  sim->begin();

  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  sim->advance(1000);
  TEST_ASSERT_TRUE(fakeA.running);
  ASSERT_STATE(State::Prank);

  sim->post(Ev::FreeFall);
  TEST_ASSERT_EQUAL_INT(1, fakeA.aborts);
  TEST_ASSERT_FALSE(fakeA.running);
  TEST_ASSERT_EQUAL_STRING("", sim->brain.currentPrankName());
  ASSERT_STATE(State::Falling);
}

static void test_lifted_held_put_down_offended(void) {
  sim->begin();
  sim->rob.resetCalls();

  sim->snap.lifted = true;
  sim->post(Ev::Lifted);
  ASSERT_STATE(State::Held);
  TEST_ASSERT_EQUAL_INT((int)Expression::Angry, (int)sim->rob.face.last);
  TEST_ASSERT_EQUAL_INT((int)Maneuver::Wiggle, (int)sim->rob.motion.lastManeuver);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 15.f, sim->brain.mood().grudge);

  sim->advance(4500);                  // protest beeps every 2 s
  ASSERT_STATE(State::Held);
  TEST_ASSERT_TRUE(sim->rob.audio.saw(Sound::ChirpDown) >= 3);

  sim->snap.lifted = false;
  sim->post(Ev::PutDown);
  ASSERT_STATE(State::Offended);
  TEST_ASSERT_TRUE(sim->rob.motion.saw(Gesture::LookAway) >= 1);
  TEST_ASSERT_FLOAT_WITHIN(0.2f, 25.f, sim->brain.mood().grudge);
}

static void test_low_battery_and_critical(void) {
  sim->ownerPresent(true);
  sim->brain.addPrank(&fakeA);
  sim->begin();
  sim->snap.vbat = 3.4f;

  sim->post(Ev::BatteryLow);
  ASSERT_STATE(State::LowBattery);
  TEST_ASSERT_EQUAL_INT((int)Expression::Sleepy, (int)sim->rob.face.last);
  TEST_ASSERT_TRUE(sim->rob.audio.saw(Sound::Yawn) >= 1);

  sim->post(Ev::BatteryCritical);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.comms.telegrams);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.power.requests);
  TEST_ASSERT_EQUAL_UINT32(10u * kMin, sim->rob.power.lastWakeMs);

  sim->advance(60 * kMin, 500);        // no pranks on a dying battery
  TEST_ASSERT_EQUAL_INT(0, fakeA.starts);
  ASSERT_STATE(State::LowBattery);
}

// ---------------------------------------------------------------- reflexes

static void test_shake_offended_and_grudge(void) {
  sim->begin();
  sim->rob.resetCalls();

  sim->post(Ev::Shake);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.f, sim->brain.mood().grudge);
  ASSERT_STATE(State::Reflex);
  TEST_ASSERT_EQUAL_INT((int)Expression::Dizzy, (int)sim->rob.face.last);

  sim->advance(3500);                  // dizzy for 3 s, then sulking
  ASSERT_STATE(State::Offended);
  TEST_ASSERT_TRUE(sim->rob.motion.saw(Gesture::LookAway) >= 1);
  TEST_ASSERT_EQUAL_INT((int)Expression::Offended, (int)sim->rob.face.last);

  sim->post(Ev::TouchHead);            // ignores petting while offended
  ASSERT_STATE(State::Offended);
  TEST_ASSERT_EQUAL_INT((int)Expression::Offended, (int)sim->rob.face.last);

  sim->advance(100 * 1000);            // 30–90 s later it is over
  ASSERT_STATE(State::Idle);
}

static void test_touch_head_long_looks_away(void) {
  sim->begin();
  sim->rob.resetCalls();

  sim->post(Ev::TouchHeadLong);
  ASSERT_STATE(State::Reflex);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.motion.saw(Gesture::LookAway));
  TEST_ASSERT_EQUAL_INT(1, sim->rob.audio.saw(Sound::Snort));
  sim->advance(3500);
  ASSERT_STATE(State::Idle);
  TEST_ASSERT_EQUAL_INT((int)Expression::Neutral, (int)sim->rob.face.last);

  // With a grudge it bites instead.
  sim->brain.mood().grudge = 60;
  sim->rob.resetCalls();
  sim->post(Ev::TouchHeadLong);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.motion.saw(Gesture::Bite));
  TEST_ASSERT_EQUAL_INT(1, sim->rob.audio.saw(Sound::Growl));
  TEST_ASSERT_EQUAL_INT((int)Expression::Angry, (int)sim->rob.face.last);
}

static void test_pet_pleased_then_neutral(void) {
  sim->begin();
  sim->rob.resetCalls();
  sim->post(Ev::TouchHead);
  ASSERT_STATE(State::Reflex);
  TEST_ASSERT_EQUAL_INT((int)Expression::Pleased, (int)sim->rob.face.last);
  sim->advance(1200);
  ASSERT_STATE(State::Idle);
  TEST_ASSERT_EQUAL_INT((int)Expression::Neutral, (int)sim->rob.face.last);
  // 20 - 10 for the touch, plus one second of boredom (0.15) while the owner is around.
  TEST_ASSERT_FLOAT_WITHIN(0.2f, 10.f, sim->brain.mood().boredom);
}

static void test_fake_button_forces_no_off(void) {
  fakeB.setName("no_off");
  sim->brain.addPrank(&fakeB);
  sim->begin();
  sim->post(Ev::FakeButton);
  TEST_ASSERT_EQUAL_INT(1, fakeB.starts);
  TEST_ASSERT_EQUAL_STRING("no_off", sim->brain.currentPrankName());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 5.f, sim->brain.mood().grudge);
}

// ---------------------------------------------------------------- sleep

static void test_sleep_after_owner_leaves_and_wake_on_touch(void) {
  sim->ownerPresent(true);
  sim->begin();
  sim->advance(2000);
  TEST_ASSERT_TRUE(sim->brain.ownerHere());

  sim->snap.ownerPresent = false;
  sim->post(Ev::OwnerLeft);
  TEST_ASSERT_FALSE(sim->brain.ownerHere());

  sim->advance(sim->cfg.sleepAfterMin * kMin - 1000, 500);
  TEST_ASSERT_TRUE(sim->brain.state() != State::Sleep);
  sim->advance(2000, 500);
  ASSERT_STATE(State::Sleep);
  TEST_ASSERT_FALSE(sim->rob.face.screen);
  TEST_ASSERT_TRUE(sim->rob.motion.relaxes >= 1);
  TEST_ASSERT_TRUE(sim->rob.audio.stops >= 1);

  sim->rob.resetCalls();
  sim->post(Ev::TouchHead);
  TEST_ASSERT_TRUE(sim->brain.state() != State::Sleep);
  TEST_ASSERT_TRUE(sim->rob.face.screen);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.motion.saw(Gesture::Wake));
  sim->advance(2000);
  TEST_ASSERT_TRUE(sim->brain.state() != State::Sleep);   // the timer restarted
}

// ---------------------------------------------------------------- commands & names

static void test_commands(void) {
  sim->cfg.toxicity = 0;
  sim->brain.addPrank(&fakeA);
  sim->begin();
  Command c;

  c = Command();
  c.id = CmdId::Say;
  strncpy(c.text, "scream", sizeof(c.text) - 1);
  sim->brain.command(c, sim->now);
  TEST_ASSERT_EQUAL_INT((int)Sound::Scream, (int)sim->rob.audio.lastSound);

  c = Command();
  c.id = CmdId::Express;
  c.arg = (int32_t)Expression::Evil;
  sim->brain.command(c, sim->now);
  TEST_ASSERT_EQUAL_INT((int)Expression::Evil, (int)sim->rob.face.last);

  c = Command();
  c.id = CmdId::Gesture;
  c.arg = (int32_t)Gesture::Nod;
  sim->brain.command(c, sim->now);
  TEST_ASSERT_EQUAL_INT((int)Gesture::Nod, (int)sim->rob.motion.lastGesture);

  c = Command();
  c.id = CmdId::Maneuver;
  c.arg = (int32_t)Maneuver::Forward;
  strncpy(c.text, "12.5", sizeof(c.text) - 1);
  sim->brain.command(c, sim->now);
  TEST_ASSERT_EQUAL_INT((int)Maneuver::Forward, (int)sim->rob.motion.lastManeuver);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 12.5f, sim->rob.motion.lastParam);

  c = Command();
  c.id = CmdId::FilmMode;
  c.arg = 1;
  sim->brain.command(c, sim->now);
  TEST_ASSERT_TRUE(sim->cfg.filmMode);

  fakeA.learned = 0.9f;
  fakeA.runs = 7;
  c = Command();
  c.id = CmdId::ResetLearning;
  sim->brain.command(c, sim->now);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.5f, fakeA.learned);
  TEST_ASSERT_EQUAL_INT(0, fakeA.runs);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.5f, sim->rob.store.getF("fake", 0));

  c = Command();
  c.id = CmdId::Provoke;
  c.arg = (int32_t)Ev::Shake;
  sim->brain.command(c, sim->now);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.f, sim->brain.mood().grudge);

  c = Command();
  c.id = CmdId::ForcePrank;
  strncpy(c.text, "fake", sizeof(c.text) - 1);
  sim->brain.command(c, sim->now);
  TEST_ASSERT_EQUAL_INT(1, fakeA.starts);
}

static void test_names_round_trip(void) {
  for (int i = 1; i < (int)Sound::_Count; ++i) {
    const Sound s = (Sound)i;
    TEST_ASSERT_EQUAL_INT(i, (int)soundFromName(soundName(s)));
  }
  TEST_ASSERT_EQUAL_STRING("smoke_detector", soundName(Sound::SmokeDetector));
  TEST_ASSERT_EQUAL_STRING("chirp_up", soundName(Sound::ChirpUp));
  TEST_ASSERT_EQUAL_STRING("evil_laugh", soundName(Sound::EvilLaugh));
  TEST_ASSERT_EQUAL_STRING("sad_trombone", soundName(Sound::SadTrombone));
  TEST_ASSERT_EQUAL_STRING("bla_bla", soundName(Sound::BlaBla));
  TEST_ASSERT_EQUAL_INT((int)Sound::Scream, (int)soundFromName("SCREAM"));
  TEST_ASSERT_EQUAL_INT((int)Sound::ChirpUp, (int)soundFromName("ChirpUp"));
  TEST_ASSERT_EQUAL_INT((int)Sound::None, (int)soundFromName("nope"));
  TEST_ASSERT_EQUAL_INT((int)Sound::None, (int)soundFromName(nullptr));
  TEST_ASSERT_EQUAL_STRING("low_battery", stateName(State::LowBattery));
  TEST_ASSERT_EQUAL_STRING("idle", stateName(State::Idle));
  TEST_ASSERT_EQUAL_STRING("suspicious", expressionName(Expression::Suspicious));
}

// ---------------------------------------------------------------- runner

static int runAll(void) {
  UNITY_BEGIN();
  RUN_TEST(test_honeymoon_blocks_pranks);
  RUN_TEST(test_scheduling_eventually_starts_prank);
  RUN_TEST(test_toxicity_zero_never_pranks);
  RUN_TEST(test_quiet_hours_block_noisy_pranks);
  RUN_TEST(test_force_prank_ignores_cooldown);
  RUN_TEST(test_learned_goes_up_after_reaction);
  RUN_TEST(test_learned_goes_down_without_reaction);
  RUN_TEST(test_save_and_restore_learning);
  RUN_TEST(test_freefall_scream_landed_dead_touch_recovers);
  RUN_TEST(test_dead_times_out_after_a_minute);
  RUN_TEST(test_freefall_aborts_running_prank);
  RUN_TEST(test_lifted_held_put_down_offended);
  RUN_TEST(test_low_battery_and_critical);
  RUN_TEST(test_shake_offended_and_grudge);
  RUN_TEST(test_touch_head_long_looks_away);
  RUN_TEST(test_pet_pleased_then_neutral);
  RUN_TEST(test_fake_button_forces_no_off);
  RUN_TEST(test_sleep_after_owner_leaves_and_wake_on_touch);
  RUN_TEST(test_commands);
  RUN_TEST(test_names_round_trip);
  return UNITY_END();
}

#ifdef ARDUINO
#include <Arduino.h>
void setup() {
  delay(2000);
  runAll();
}
void loop() {}
#else
int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  return runAll();
}
#endif
