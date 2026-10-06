// Troll Bot — host unit tests for the brain (PlatformIO Unity, `pio test -e native`).
// A Sim drives Brain exactly like brainTask does: events, a 50 Hz-ish tick with a snapshot,
// and Tick1s once per simulated second. The body is the recording mock from mock_robot.h.
#include <unity.h>
#include <string.h>
#include <string>
#include <vector>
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

// The brain's log sink: every line lands here.
std::vector<std::string> logLines;
void logSink(const char* line) { logLines.push_back(line ? line : ""); }
int logCount(const char* needle) {
  int n = 0;
  for (const std::string& l : logLines) n += l.find(needle) != std::string::npos ? 1 : 0;
  return n;
}
int logIndex(const char* needle, int from = 0) {
  for (int i = from; i < (int)logLines.size(); ++i) {
    if (logLines[(size_t)i].find(needle) != std::string::npos) return i;
  }
  return -1;
}
void sendCmd(CmdId id, int32_t arg = 0, const char* text = nullptr) {
  Command c;
  c.id = id;
  c.arg = arg;
  if (text) strncpy(c.text, text, sizeof(c.text) - 1);
  sim->brain.command(c, sim->now);
}

}  // namespace

#define ASSERT_STATE(expected) TEST_ASSERT_EQUAL_INT((int)(expected), sim->stateInt())

extern "C" {
void setUp(void) {
  fakeA = FakePrank("fake");
  fakeB = FakePrank("silent");
  logLines.clear();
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
  // Nothing of the brain's own may make a sound at night: no scheming hehe, no idle sigh.
  TEST_ASSERT_EQUAL_INT(0, sim->rob.audio.saw(Sound::Hehe));
  TEST_ASSERT_EQUAL_INT(0, sim->rob.audio.saw(Sound::Sigh));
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
#if HAS_WHEELS
  TEST_ASSERT_EQUAL_INT((int)Maneuver::Wiggle, (int)sim->rob.motion.lastManeuver);
#else
  TEST_ASSERT_EQUAL_INT(0, sim->rob.motion.maneuvers);   // Lite: nothing to spin in the air
#endif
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
  TEST_ASSERT_EQUAL_INT((int)Sound::Yawn, (int)sim->rob.audio.lastSound);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.store.getI("crit_said", 0));
  // The goodbye needs time (the Yawn has to play): no deep sleep in the same tick.
  TEST_ASSERT_EQUAL_INT(0, sim->rob.power.requests);
  sim->advance(9000);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.power.requests);
  sim->advance(2000);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.power.requests);
  TEST_ASSERT_EQUAL_UINT32(60u * kMin, sim->rob.power.lastWakeMs);

  sim->advance(60 * kMin, 500);        // no pranks on a dying battery
  TEST_ASSERT_EQUAL_INT(0, fakeA.starts);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.power.requests);
  ASSERT_STATE(State::LowBattery);
}

static void test_held_protest_falls_silent(void) {
  sim->begin();
  sim->snap.lifted = true;
  sim->post(Ev::Lifted);
  ASSERT_STATE(State::Held);

  sim->advance(40000);                 // the beeping is capped at 30 s
  ASSERT_STATE(State::Held);
  sim->rob.resetCalls();
  sim->advance(20000);
  ASSERT_STATE(State::Held);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.audio.saw(Sound::ChirpDown));
}

static void test_timer_wake_is_not_a_power_on(void) {
  sim->cfg.honeymoonMin = 15;
  sim->ownerPresent(true);
  sim->brain.addPrank(&fakeA);
  sim->brain.begin(sim->now, true);    // booted by the deep-sleep timer
  sim->tick();
  TEST_ASSERT_FALSE(sim->telemetry().honeymoon);

  // Without a radar the presence fallback must not claim that somebody is here.
  sim->snap.radarOk = false;
  sim->tick();
  TEST_ASSERT_FALSE(sim->brain.ownerHere());
}

static void test_no_battery_sensed_is_not_an_empty_battery(void) {
  sim->snap.vbat = 0.0f;               // USB only / hidden switch off / divider not wired
  sim->begin();
  sim->advance(3000);

  sim->post(Ev::BatteryLow);
  sim->post(Ev::BatteryCritical);
  sim->advance(30000);
  ASSERT_STATE(State::Idle);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.power.requests);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.audio.saw(Sound::Yawn));
}

static void test_critical_goodbye_is_not_repeated_after_timer_wake(void) {
  sim->rob.store.putI("crit_said", 1); // said before the deep sleep this boot woke up from
  sim->snap.vbat = 3.3f;
  sim->begin();

  sim->post(Ev::BatteryCritical);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.audio.saw(Sound::Yawn));
  sim->advance(2000);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.power.requests);

  // A recovered battery forgets the flag: the next goodbye is said aloud again.
  Sim s2;
  s2.rob.store = sim->rob.store;
  s2.snap.vbat = 3.9f;
  s2.begin();
  s2.advance(1000);
  TEST_ASSERT_EQUAL_INT(0, s2.rob.store.getI("crit_said", 1));
}

static void test_charger_cancels_the_goodbye(void) {
  sim->begin();
  sim->snap.vbat = 3.3f;
  sim->post(Ev::BatteryCritical);
  sim->advance(3000);
  sim->snap.vbat = 4.3f;
  sim->snap.charging = true;
  sim->post(Ev::ChargerConnected);
  sim->advance(20000);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.power.requests);
  ASSERT_STATE(State::Idle);
}

static void test_low_battery_is_level_triggered(void) {
  sim->cfg.toxicity = 0;
  sim->begin();
  sim->snap.vbat = 3.45f;              // the BatteryLow event never arrives
  sim->advance(5000);
  ASSERT_STATE(State::LowBattery);

  // Knocked off the desk and revived: back to LowBattery, not to pranking on a sagging cell.
  sim->post(Ev::FreeFall);
  sim->post(Ev::Landed);
  ASSERT_STATE(State::Dead);
  sim->post(Ev::TouchHead);
  sim->advance(4000);
  ASSERT_STATE(State::LowBattery);

  sim->snap.vbat = 3.9f;
  sim->advance(1000);
  ASSERT_STATE(State::Idle);
}

static void test_wheels_off_means_no_motors(void) {
  sim->cfg.toxicity = 0;
  sim->cfg.wheelsEnabled = false;
  fakeA.wheels = true;
  sim->brain.addPrank(&fakeA);
  sim->begin();
  sim->rob.resetCalls();

  TEST_ASSERT_FALSE(sim->brain.forcePrank("fake", sim->now));
  TEST_ASSERT_EQUAL_INT(0, fakeA.starts);

  Command c;
  c.id = CmdId::Maneuver;
  c.arg = (int32_t)Maneuver::Forward;
  sim->brain.command(c, sim->now);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.motion.maneuvers);

  sim->snap.lifted = true;
  sim->post(Ev::Lifted);
  ASSERT_STATE(State::Held);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.motion.maneuvers);   // no Wiggle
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

static void test_background_prank_keeps_reflexes(void) {
  sim->cfg.toxicity = 0;
  fakeB.setName("smoke_det");          // waits in the background for minutes
  fakeB.inBackground = true;
  fakeB.ticksToRun = 1000000;
  fakeA.ticksToRun = 1000000;          // any other prank owns the body
  sim->brain.addPrank(&fakeA);
  sim->brain.addPrank(&fakeB);
  sim->begin();

  TEST_ASSERT_TRUE(sim->brain.forcePrank("smoke_det", sim->now));
  sim->advance(1000);
  sim->rob.resetCalls();
  sim->post(Ev::TouchHead);
  ASSERT_STATE(State::Reflex);
  TEST_ASSERT_EQUAL_INT((int)Expression::Pleased, (int)sim->rob.face.last);
  TEST_ASSERT_EQUAL_INT(0, fakeB.aborts);
  TEST_ASSERT_EQUAL_STRING("smoke_det", sim->brain.currentPrankName());
  const int updates = fakeB.updates;
  sim->advance(1500);
  ASSERT_STATE(State::Prank);          // the prank went on underneath
  TEST_ASSERT_TRUE(fakeB.running);
  TEST_ASSERT_TRUE(fakeB.updates > updates);
  TEST_ASSERT_TRUE(sim->rob.face.idle);

  sim->advance(2 * kMin);              // idle fidgets keep the body alive meanwhile
  TEST_ASSERT_TRUE(sim->rob.motion.gestures + sim->rob.face.looks >= 1);
  ASSERT_STATE(State::Prank);

  sim->post(Ev::Shake);                // a heavy reflex still pre-empts it
  TEST_ASSERT_EQUAL_INT(1, fakeB.aborts);

  sim->advance(150 * 1000);            // dizzy, offended, idle again
  ASSERT_STATE(State::Idle);
  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  sim->advance(1000);
  sim->rob.resetCalls();
  sim->post(Ev::TouchHead);
  ASSERT_STATE(State::Prank);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.face.saw(Expression::Pleased));
  TEST_ASSERT_EQUAL_INT(0, fakeA.aborts);
}

static void test_own_noise_is_not_a_reaction(void) {
  sim->cfg.toxicity = 0;
  sim->brain.addPrank(&fakeA);
  sim->begin();
  sim->rob.resetCalls();

  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  sim->rob.audio.busyFlag = true;      // the prank's own sound is playing
  sim->snap.micEnvelope = 2000;
  sim->snap.micPeak = 2000;
  sim->advance(1000);
  sim->post(Ev::Loud);
  sim->post(Ev::Clap);
  sim->post(Ev::Talking);
  ASSERT_STATE(State::Idle);           // no smug answer to itself
  TEST_ASSERT_EQUAL_INT(0, sim->rob.audio.saw(Sound::Hehe));
  sim->rob.audio.busyFlag = false;
  sim->snap.micEnvelope = 0;
  sim->snap.micPeak = 0;
  sim->advance(500);
  sim->post(Ev::Clap);                 // the tail of the sound is still ours
  sim->advance(25000);

  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.425f, fakeA.learned);
  TEST_ASSERT_EQUAL_INT(0, fakeA.reactions);

  // Quiet again: a shout is a shout.
  sim->post(Ev::Loud);
  ASSERT_STATE(State::Reflex);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.audio.saw(Sound::Hehe));
}

static void test_object_in_front_of_a_wheels_prank_is_not_the_owner(void) {
  sim->cfg.toxicity = 0;
  sim->cfg.wheelsEnabled = true;       // the brain is the same on both variants; Lite only never loads it as on
  fakeA.wheels = true;
  fakeA.ticksToRun = 30;
  sim->brain.addPrank(&fakeA);
  sim->begin();
  sim->rob.resetCalls();

  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  sim->snap.motorsBusy = true;         // drives up to the mug
  sim->advance(1000);
  sim->snap.motorsBusy = false;
  sim->advance(1000);
  sim->post(Ev::OwnerLeaningIn);       // the ToF sees the mug
  TEST_ASSERT_EQUAL_INT(0, sim->rob.face.saw(Expression::Innocent));
  sim->advance(30000);
  TEST_ASSERT_EQUAL_INT(1, fakeA.runs);
  TEST_ASSERT_EQUAL_INT(0, fakeA.reactions);
}

// ---------------------------------------------------------------- sleep

static void test_sleep_command_is_not_deep_sleep(void) {
  sim->cfg.toxicity = 0;
  sim->ownerPresent(true);
  sim->begin();
  sim->advance(200 * kMin, 1000);      // at the desk for longer than deepSleepAfterMin
  ASSERT_STATE(State::Idle);

  Command c;
  c.id = CmdId::Sleep;
  sim->brain.command(c, sim->now);
  ASSERT_STATE(State::Sleep);
  sim->advance(10 * kMin, 1000);
  ASSERT_STATE(State::Sleep);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.power.requests);

  // He leaves: deepSleepAfterMin later the robot may switch off for real.
  sim->snap.ownerPresent = false;
  sim->post(Ev::OwnerLeft);
  sim->advance(sim->cfg.deepSleepAfterMin * kMin - 5000, 1000);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.power.requests);
  sim->advance(10000, 1000);
  TEST_ASSERT_EQUAL_INT(1, sim->rob.power.requests);
}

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
  sim->cfg.wheelsEnabled = true;       // the brain is the same on both variants; Lite only never loads it as on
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

// ---------------------------------------------------------------- pause (self-test, console)

static void test_pause_leaves_the_body_alone(void) {
  sim->cfg.wheelsEnabled = true;       // the brain is the same on both variants; Lite only never loads it as on
  sim->ownerPresent(true);
  fakeA.ticksToRun = 1000000;
  sim->brain.addPrank(&fakeA);
  sim->begin();
  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  sim->advance(1000);
  ASSERT_STATE(State::Prank);
  sim->brain.mood().grudge = 40;

  sim->rob.resetCalls();
  sendCmd(CmdId::Pause, 1);
  TEST_ASSERT_TRUE(sim->brain.paused());
  TEST_ASSERT_EQUAL_INT(1, fakeA.aborts);                 // the prank was aborted, not dropped
  ASSERT_STATE(State::Idle);
  TEST_ASSERT_EQUAL_STRING("", sim->brain.currentPrankName());
  TEST_ASSERT_TRUE(sim->rob.motion.stops >= 1);
  TEST_ASSERT_TRUE(sim->rob.motion.cancels >= 1);
  TEST_ASSERT_TRUE(sim->rob.audio.stops >= 1);
  TEST_ASSERT_TRUE(sim->rob.face.screen);
  TEST_ASSERT_FALSE(sim->rob.face.idle);
  TEST_ASSERT_TRUE(sim->telemetry().paused);

  // Paused: no reflexes, no safety choreography, no pranks, no idle fidgets, mood frozen.
  sim->rob.resetCalls();
  const float grudge = sim->brain.mood().grudge;
  const float boredom = sim->brain.mood().boredom;
  sim->post(Ev::TouchHead);
  sim->post(Ev::Shake);
  sim->post(Ev::FakeButton);
  sim->snap.freeFall = true;
  sim->advance(2000);
  sim->snap.freeFall = false;
  sim->snap.lifted = true;
  sim->advance(2000);
  sim->snap.lifted = false;
  sim->snap.vbat = 3.0f;
  sim->advance(3 * 60 * kMin, 500);
  sim->snap.vbat = 4.0f;
  ASSERT_STATE(State::Idle);
  TEST_ASSERT_EQUAL_INT(1, fakeA.starts);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.audio.plays);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.motion.gestures);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.motion.maneuvers);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.face.sets);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.power.requests);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, grudge, sim->brain.mood().grudge);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, boredom, sim->brain.mood().boredom);

  // A prank cannot be forced, the robot cannot be sent to sleep...
  TEST_ASSERT_FALSE(sim->brain.forcePrank("fake", sim->now));
  sendCmd(CmdId::ForcePrank, 0, "fake");
  sendCmd(CmdId::Sleep);
  TEST_ASSERT_EQUAL_INT(1, fakeA.starts);
  ASSERT_STATE(State::Idle);
  // ...but the body answers direct commands: that is what the pause is for.
  sendCmd(CmdId::Say, 0, "beep");
  TEST_ASSERT_EQUAL_INT((int)Sound::Beep, (int)sim->rob.audio.lastSound);
  sendCmd(CmdId::Gesture, (int32_t)Gesture::Nod);
  TEST_ASSERT_EQUAL_INT((int)Gesture::Nod, (int)sim->rob.motion.lastGesture);
  sendCmd(CmdId::Express, (int32_t)Expression::Evil);
  TEST_ASSERT_EQUAL_INT((int)Expression::Evil, (int)sim->rob.face.last);
  sendCmd(CmdId::Maneuver, (int32_t)Maneuver::Forward, "3");
  TEST_ASSERT_EQUAL_INT((int)Maneuver::Forward, (int)sim->rob.motion.lastManeuver);
  sendCmd(CmdId::Pause, 1);                               // twice is harmless
  TEST_ASSERT_TRUE(sim->brain.paused());

  // Resume: the robot is itself again and pranks come back.
  sendCmd(CmdId::Pause, 0);
  TEST_ASSERT_FALSE(sim->brain.paused());
  TEST_ASSERT_FALSE(sim->telemetry().paused);
  ASSERT_STATE(State::Idle);
  TEST_ASSERT_TRUE(sim->rob.face.idle);
  TEST_ASSERT_TRUE(sim->rob.face.screen);
  TEST_ASSERT_EQUAL_INT((int)Expression::Neutral, (int)sim->rob.face.last);
  fakeA.ticksToRun = 0;
  sim->advance(3 * 60 * kMin, 500);
  TEST_ASSERT_TRUE(fakeA.starts >= 2);
  // The reflexes are back as well.
  sim->advance(5000);
  sim->post(Ev::FreeFall);
  ASSERT_STATE(State::Falling);
}

static void test_pause_from_any_state(void) {
  sim->ownerPresent(true);
  sim->begin();
  sendCmd(CmdId::Sleep);
  ASSERT_STATE(State::Sleep);
  TEST_ASSERT_FALSE(sim->rob.face.screen);
  sendCmd(CmdId::Pause, 1);
  ASSERT_STATE(State::Idle);
  TEST_ASSERT_TRUE(sim->rob.face.screen);                 // the display test needs the screen
  sendCmd(CmdId::Pause, 0);

  sim->snap.lifted = true;
  sim->tick();
  ASSERT_STATE(State::Held);
  sendCmd(CmdId::Pause, 1);
  ASSERT_STATE(State::Idle);
  sim->rob.resetCalls();
  sim->advance(10000);
  TEST_ASSERT_EQUAL_INT(0, sim->rob.audio.plays);          // no protest beeps during the test
  sendCmd(CmdId::Pause, 0);
  sim->tick();
  ASSERT_STATE(State::Held);                              // still in the hand: picked up again
}

// ---------------------------------------------------------------- log sink

static void test_log_lines(void) {
  sim->rob.api.log = logSink;
  sim->ownerPresent(true);
  fakeA.ticksToRun = 5;
  sim->brain.addPrank(&fakeA);
  sim->begin();
  TEST_ASSERT_TRUE(logIndex("[BRAIN] state boot -> idle") >= 0);
  TEST_ASSERT_TRUE(logIndex("[BRAIN] next prank in ") >= 0);

  // Events: the name and the argument, never Tick1s.
  sim->post(Ev::TouchNose, 2);
  char want[64];
  snprintf(want, sizeof(want), "[EV] t=%lu TouchNose arg=2", (unsigned long)sim->now);
  TEST_ASSERT_EQUAL_INT(1, logCount(want));
  TEST_ASSERT_TRUE(logIndex("[BRAIN] state idle -> reflex") >= 0);
  sim->advance(5000);
  TEST_ASSERT_EQUAL_INT(0, logCount("Tick1s"));
  TEST_ASSERT_TRUE(logIndex("[BRAIN] state reflex -> idle") >= 0);

  // A prank from start to the learning step.
  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  const int start = logIndex("[BRAIN] prank start fake forced=1");
  TEST_ASSERT_TRUE(start >= 0);
  TEST_ASSERT_TRUE(logIndex("[BRAIN] state idle -> prank") >= 0);
  sim->advance(1000);
  sim->post(Ev::Clap, 1200);
  const int end = logIndex("[BRAIN] prank end fake aborted=0 reacted=0 learned=0.50", start);
  TEST_ASSERT_TRUE(end > start);
  TEST_ASSERT_TRUE(logIndex("[BRAIN] state prank -> idle", start) > start);
  TEST_ASSERT_TRUE(logIndex("[BRAIN] next prank in ", end) > end);
  TEST_ASSERT_TRUE(logIndex(" Clap arg=1200") >= 0);
  sim->advance(40000);
  TEST_ASSERT_TRUE(logIndex("[BRAIN] learn fake reacted=1 learned=0.57 runs=1", end) > end);

  // Aborted by a reflex.
  fakeA.ticksToRun = 100000;
  TEST_ASSERT_TRUE(sim->brain.forcePrank("fake", sim->now));
  sim->advance(1000);
  sim->post(Ev::Shake);
  TEST_ASSERT_TRUE(logIndex("[BRAIN] prank end fake aborted=1") >= 0);

  // Refusals say why.
  TEST_ASSERT_FALSE(sim->brain.forcePrank("nope", sim->now));
  TEST_ASSERT_TRUE(logIndex("[BRAIN] prank refused nope reason=unknown") >= 0);

  // The mood once a minute.
  logLines.clear();
  sim->advance(5 * kMin, 200);
  const int moods = logCount("[MOOD] bored=");
  TEST_ASSERT_TRUE(moods >= 4 && moods <= 6);
  const int m = logIndex("[MOOD] bored=");
  TEST_ASSERT_TRUE(logLines[(size_t)m].find(" grudge=") != std::string::npos);
  TEST_ASSERT_TRUE(logLines[(size_t)m].find(" bold=") != std::string::npos);
  TEST_ASSERT_TRUE(logLines[(size_t)m].find(" fatigue=") != std::string::npos);

  // Paused: events are still logged (bring-up), nothing else happens.
  sendCmd(CmdId::Pause, 1);
  TEST_ASSERT_TRUE(logIndex("[BRAIN] paused") >= 0);
  logLines.clear();
  sim->post(Ev::TouchHead, 0);
  TEST_ASSERT_EQUAL_INT(1, logCount(" TouchHead arg=0"));
  TEST_ASSERT_EQUAL_INT(0, logCount("[BRAIN] state"));
  TEST_ASSERT_FALSE(sim->brain.forcePrank("fake", sim->now));
  TEST_ASSERT_TRUE(logIndex("[BRAIN] prank refused fake reason=paused") >= 0);
  sendCmd(CmdId::Pause, 0);
  TEST_ASSERT_TRUE(logIndex("[BRAIN] resumed") >= 0);

  // Every line is one line, starts with its tag and fits the buffer.
  for (const std::string& l : logLines) {
    TEST_ASSERT_TRUE(l.size() > 4 && l.size() < 128);
    TEST_ASSERT_EQUAL_CHAR('[', l[0]);
    TEST_ASSERT_TRUE(l.find('\n') == std::string::npos);
  }
}

static void test_names_for_the_console(void) {
  TEST_ASSERT_EQUAL_STRING("TouchHead", eventName(Ev::TouchHead));
  TEST_ASSERT_EQUAL_STRING("Tick1s", eventName(Ev::Tick1s));
  TEST_ASSERT_EQUAL_STRING("?", eventName(Ev::_Count));
  for (int i = 0; i < (int)Gesture::_Count; ++i) {
    TEST_ASSERT_EQUAL_INT(i, gestureFromName(gestureName((Gesture)i)));
  }
  for (int i = 0; i < (int)Maneuver::_Count; ++i) {
    TEST_ASSERT_EQUAL_INT(i, maneuverFromName(maneuverName((Maneuver)i)));
  }
  for (int i = 0; i < (int)Expression::_Count; ++i) {
    TEST_ASSERT_EQUAL_INT(i, expressionFromName(expressionName((Expression)i)));
  }
  TEST_ASSERT_EQUAL_INT((int)Gesture::PawSwipe, gestureFromName("PawSwipe"));
  TEST_ASSERT_EQUAL_INT((int)Gesture::LookAtOwner, gestureFromName("look-at-owner"));
  TEST_ASSERT_EQUAL_INT((int)Maneuver::GoToEdge, maneuverFromName("GoToEdge"));
  TEST_ASSERT_EQUAL_INT((int)Expression::Evil, expressionFromName("EVIL"));
  TEST_ASSERT_EQUAL_INT(-1, gestureFromName("moonwalk"));
  TEST_ASSERT_EQUAL_INT(-1, maneuverFromName(""));
  TEST_ASSERT_EQUAL_INT(-1, expressionFromName(nullptr));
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
  RUN_TEST(test_held_protest_falls_silent);
  RUN_TEST(test_timer_wake_is_not_a_power_on);
  RUN_TEST(test_low_battery_and_critical);
  RUN_TEST(test_no_battery_sensed_is_not_an_empty_battery);
  RUN_TEST(test_critical_goodbye_is_not_repeated_after_timer_wake);
  RUN_TEST(test_charger_cancels_the_goodbye);
  RUN_TEST(test_low_battery_is_level_triggered);
  RUN_TEST(test_wheels_off_means_no_motors);
  RUN_TEST(test_shake_offended_and_grudge);
  RUN_TEST(test_touch_head_long_looks_away);
  RUN_TEST(test_pet_pleased_then_neutral);
  RUN_TEST(test_fake_button_forces_no_off);
  RUN_TEST(test_background_prank_keeps_reflexes);
  RUN_TEST(test_own_noise_is_not_a_reaction);
  RUN_TEST(test_object_in_front_of_a_wheels_prank_is_not_the_owner);
  RUN_TEST(test_sleep_command_is_not_deep_sleep);
  RUN_TEST(test_sleep_after_owner_leaves_and_wake_on_touch);
  RUN_TEST(test_commands);
  RUN_TEST(test_pause_leaves_the_body_alone);
  RUN_TEST(test_pause_from_any_state);
  RUN_TEST(test_log_lines);
  RUN_TEST(test_names_for_the_console);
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
