// Troll Bot — host tests for the real pranks (PlatformIO Unity, `pio test -e native` for the
// Full robot, `pio test -e native_lite` for the Lite robot without the chassis). The chassis
// pranks and the wheel branches of dodge / phone_vib are tested only with HAS_WHEELS; the Lite
// branches only without it; everything else runs in both configurations.
//
// The pranks run against the simulated body from test/common/sim_robot.h at 50 Hz simulated
// ticks. Two rigs:
//   Rig       drives one prank directly through Ctx (start / update / abort), the way the
//             brain does, with a scripted sensor timeline;
//   BrainRig  the whole brain with every registered prank, the log sink attached.
// Every run has a watchdog: a prank that is still running after its limit fails the test.
#include <unity.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <functional>
#include <string>
#include <vector>
#include "config.h"
#include "core/brain.h"
#include "pranks/pranks.h"
#include "pranks/registry.h"
#include "pranks/strings_ru.h"
#include "sim_robot.h"

using namespace troll;
using namespace troll::test;

namespace {

constexpr uint32_t kSec = 1000u;
constexpr uint32_t kMin = 60u * kSec;
constexpr int      kPrankCount = HAS_WHEELS ? 17 : 14;   // registry.cpp

char g_msg[240];
const char* msg(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_msg, sizeof(g_msg), fmt, ap);
  va_end(ap);
  return g_msg;
}

// ------------------------------------------------------------ direct rig: one prank, no brain
struct Rig {
  SimRobot rob;
  Settings cfg;
  Mood     mood;
  Rng      rng;
  Prank*   prank = nullptr;
  bool     running = false;
  bool     ownerFallback = true;      // "ownerHere" when there is no radar
  float    ownerHeading = 0;
  bool     quietHours = false;
  uint32_t startedAt = 0, endedAt = 0;

  explicit Rig(uint32_t seed) {
    TestRng::seed(seed);
    rng.next = TestRng::next;
    cfg.toxicity = 3;
    rob.world.owner(true, 80);
    rob.publish();
  }

  Ctx ctx() {
    const bool here = rob.snap.radarOk ? rob.snap.ownerPresent : ownerFallback;
    return Ctx{rob.snap, mood, cfg, rob.api, rng, rob.now, here, ownerHeading, quietHours,
               cfg.filmMode};
  }
  void start(Prank& p) {
    prank = &p;
    rob.world.t0 = rob.now;          // cue times count from the start of the prank
    rob.face.idle = false;           // the brain switches the idle face off in State::Prank
    rob.publish();
    startedAt = endedAt = rob.now;
    running = true;
    Ctx c = ctx();
    p.start(c);
  }
  bool tick() {
    rob.step();
    if (!running) return false;
    Ctx c = ctx();
    running = prank->update(c);
    if (!running) endedAt = rob.now;
    return running;
  }
  uint32_t elapsedMs() const { return rob.now - startedAt; }
  uint32_t rel(uint32_t t) const { return t - startedAt; }

  // Runs to the end. The watchdog fails the test when the prank outlives `limitMs`.
  uint32_t runToEnd(uint32_t limitMs) {
    while (running) {
      tick();
      if (running && elapsedMs() > limitMs) {
        rob.trace.dump(startedAt);
        TEST_FAIL_MESSAGE(msg("watchdog: %s still runs after %lu ms", prank->name(),
                              (unsigned long)limitMs));
      }
    }
    return endedAt - startedAt;
  }
  // Runs for `ms` at most. Returns true when the prank is still running.
  bool runFor(uint32_t ms) {
    const uint32_t until = rob.now + ms;
    while (running && (int32_t)(until - rob.now) > 0) tick();
    return running;
  }
  // Runs until the body has done `s`. Returns false when the prank ended first.
  bool runUntil(Step s, uint32_t limitMs) {
    while (running && rob.trace.count(s) == 0) {
      tick();
      if (elapsedMs() > limitMs) {
        rob.trace.dump(startedAt);
        TEST_FAIL_MESSAGE(msg("watchdog: %s never reached %s %d", prank->name(), actName(s.act),
                              s.value));
      }
    }
    return rob.trace.count(s) > 0;
  }
  void abortNow() {
    Ctx c = ctx();
    prank->abort(c);
    running = false;
    endedAt = rob.now;
  }
  // The body keeps moving for a moment after the prank is over.
  void settle(uint32_t ms = 2500) {
    const uint32_t until = rob.now + ms;
    while ((int32_t)(until - rob.now) > 0) rob.step();
  }
  std::vector<uint32_t> times(Step s) const {
    std::vector<uint32_t> out;
    for (const Rec& r : rob.trace.recs) {
      if (r.act == s.act && r.value == s.value) out.push_back(r.t - startedAt);
    }
    return out;
  }
  int count(Step s) const { return rob.trace.count(s); }
};

std::vector<Rig*>   g_rigs;
std::vector<Prank*> g_pranks;

Rig& newRig(uint32_t seed = 0xC0FFEEu) {
  Rig* r = new Rig(seed);
  g_rigs.push_back(r);
  return *r;
}

template <class P>
P& make() {
  P* p = new P();
  g_pranks.push_back(p);
  return *p;
}

using Setup = std::function<void(Rig&)>;

#define ASSERT_ORDER(rig, ...)                                                         \
  do {                                                                                 \
    int bad_ = -1;                                                                     \
    if (!(rig).rob.trace.inOrder({__VA_ARGS__}, &bad_)) {                              \
      (rig).rob.trace.dump((rig).startedAt);                                           \
      TEST_FAIL_MESSAGE(msg("sequence broken: step %d of the expected order is missing", bad_)); \
    }                                                                                  \
  } while (0)

#define ASSERT_NEVER(rig, step)                                                        \
  do {                                                                                 \
    if ((rig).count(step) != 0) {                                                      \
      (rig).rob.trace.dump((rig).startedAt);                                           \
      TEST_FAIL_MESSAGE(msg("unexpected %s %d", actName((step).act), (step).value));   \
    }                                                                                  \
  } while (0)

// The body after a prank, finished or aborted: nothing drives, the paw is in, the screen is
// on, and a prank that is over stays over.
void checkBody(Rig& r, const char* what, bool aborted) {
  r.settle();
  const char* name = r.prank ? r.prank->name() : "?";
  if (!r.rob.wheelsQuiet()) {
    r.rob.trace.dump(r.startedAt);
    TEST_FAIL_MESSAGE(msg("%s (%s): the wheels are still driving", name, what));
  }
  if (!r.rob.pawRetracted()) {
    r.rob.trace.dump(r.startedAt);
    TEST_FAIL_MESSAGE(msg("%s (%s): the paw was left out", name, what));
  }
  TEST_ASSERT_TRUE_MESSAGE(r.rob.face.screenOn, msg("%s (%s): the screen was left off", name, what));
  if (aborted) {
    TEST_ASSERT_EQUAL_INT_MESSAGE((int)Expression::Neutral, (int)r.rob.face.cur,
                                  msg("%s (%s): the face is not neutral after abort()", name, what));
  }
  Ctx c = r.ctx();
  TEST_ASSERT_FALSE_MESSAGE(r.prank->update(c), msg("%s (%s): update() came back to life", name, what));
}

template <class P>
uint32_t playThrough(Rig& r, const Setup& setup, bool film, uint32_t limitMs) {
  P& p = make<P>();
  r.cfg.filmMode = film;
  if (setup) setup(r);
  r.start(p);
  return r.runToEnd(limitMs);
}

template <class P>
void checkFilmFaster(const Setup& setup, uint32_t limitNormalMs, uint32_t limitFilmMs) {
  Rig& a = newRig();
  const uint32_t normal = playThrough<P>(a, setup, false, limitNormalMs);
  checkBody(a, "normal", false);
  Rig& b = newRig();
  const uint32_t film = playThrough<P>(b, setup, true, limitFilmMs);
  checkBody(b, "film", false);
  TEST_ASSERT_TRUE_MESSAGE(film < normal, msg("%s: film mode took %lu ms, normal mode %lu ms",
                                              b.prank->name(), (unsigned long)film,
                                              (unsigned long)normal));
}

// abort() at each of `points` (ms after the start), normal and film mode.
template <class P>
void abortSweep(const Setup& setup, std::initializer_list<uint32_t> points, int minAborts = 3) {
  for (int film = 0; film < 2; ++film) {
    int aborts = 0;
    for (uint32_t at : points) {
      Rig& r = newRig();
      P& p = make<P>();
      r.cfg.filmMode = film != 0;
      if (setup) setup(r);
      r.start(p);
      const bool alive = r.runFor(at);
      if (alive) {
        r.abortNow();
        ++aborts;
      }
      checkBody(r, msg("%s, abort at %lu ms%s", alive ? "aborted" : "finished", (unsigned long)at,
                       film ? ", film" : ""),
                alive);
    }
    TEST_ASSERT_TRUE_MESSAGE(aborts >= minAborts, "the sweep aborted too few running pranks");
  }
}

// Sensors gone mad: the prank has to end anyway and leave the body sane.
void scriptChaos(Rig& r, uint32_t seed, uint32_t spanMs) {
  static const uint16_t tofs[] = {8190, 600, 300, 190, 140, 90, 40};
  uint32_t x = seed * 2654435761u + 12345u;
  auto rnd = [&x](uint32_t n) {
    x = x * 1664525u + 1013904223u;
    return (x >> 8) % n;
  };
  SimWorld& w = r.rob.world;
  for (uint32_t t = 100; t < spanMs; t += 200 + rnd(3000)) {
    switch (rnd(10)) {
      case 0: w.tofAt(t, tofs[rnd(7)]); break;
      case 1: w.touchBetween((uint8_t)rnd(3), t, t + 100 + rnd(3000)); break;
      case 2: w.clapAt(t); break;
      case 3: w.shoutBetween(t, t + 300 + rnd(3000)); break;
      case 4: w.talkBetween(t, t + 500 + rnd(8000)); break;
      case 5: w.pressAt(t, 100 + rnd(400)); break;
      case 6: w.ownerAt(t, rnd(3) != 0, (uint16_t)(30 + rnd(250)), rnd(2) != 0); break;
      case 7: {
        const bool on = rnd(2) != 0;
        const uint8_t i = (uint8_t)rnd(3);
        w.at(t, [on, i](SensorSnapshot& s) { s.cliff[i] = on; });
        break;
      }
      case 8:
        w.at(t, [](SensorSnapshot& s) { s.lifted = true; });
        w.at(t + 500 + rnd(4000), [](SensorSnapshot& s) { s.lifted = false; });
        break;
      default:
        w.at(t, [](SensorSnapshot& s) { s.radarOk = !s.radarOk; });
        break;
    }
  }
}

template <class P>
void chaos(uint32_t limitNormalMs, uint32_t limitFilmMs) {
  for (uint32_t seed = 1; seed <= 4; ++seed) {
    for (int film = 0; film < 2; ++film) {
      Rig& r = newRig(0xABCD00u + seed);
      const uint32_t limit = film ? limitFilmMs : limitNormalMs;
      r.rob.motion.fail[(int)Maneuver::Wander] = (seed == 2);
      r.rob.motion.refuse[(int)Maneuver::Backward] = (seed == 3);
      r.rob.desk().objectMovable = (seed % 2) == 0;
      playThrough<P>(r, [seed, limit](Rig& rr) { scriptChaos(rr, seed, limit); }, film != 0, limit);
      checkBody(r, msg("chaos seed %lu%s", (unsigned long)seed, film ? ", film" : ""), false);
    }
  }
}

// ------------------------------------------------------------ brain rig: the whole brain
std::vector<std::string>* g_log = nullptr;
void logSink(const char* line) {
  if (g_log) g_log->push_back(line ? line : "");
}

struct BrainRig {
  SimRobot rob;
  Settings cfg;
  Rng      rng;
  Brain    brain;
  std::vector<std::string> log;
  uint32_t lastSec = 0;
  uint32_t forcedAt = 0;

  BrainRig() : brain(rob.api, cfg, rng) {
    TestRng::seed(0xBEEF01u);
    rng.next = TestRng::next;
    cfg.honeymoonMin = 0;
    cfg.toxicity = 3;
    rob.api.log = logSink;
    g_log = &log;
    rob.world.owner(true, 80);
    rob.publish();
  }
  ~BrainRig() { g_log = nullptr; }

  void begin() {
    registerAllPranks(brain);
    brain.begin(rob.now);
    lastSec = rob.now;
    tickBrain();
  }
  void post(Ev type, int32_t arg = 0) {
    Event e;
    e.type = type;
    e.arg = arg;
    e.t = rob.now;
    brain.onEvent(e, rob.now);
  }
  void cmd(CmdId id, int32_t arg = 0, const char* text = nullptr) {
    Command c;
    c.id = id;
    c.arg = arg;
    if (text) {
      strncpy(c.text, text, sizeof(c.text) - 1);
      c.text[sizeof(c.text) - 1] = 0;
    }
    brain.command(c, rob.now);
  }
  void tickBrain() { brain.tick(rob.snap, rob.now); }
  void tick() {
    rob.step();
    if (rob.now - lastSec >= 1000) {
      lastSec = rob.now;
      post(Ev::Tick1s);
    }
    tickBrain();
  }
  void advance(uint32_t ms) {
    const uint32_t until = rob.now + ms;
    while ((int32_t)(until - rob.now) > 0) tick();
  }
  bool force(const char* name) {
    rob.world.t0 = rob.now;
    forcedAt = rob.now;
    rob.trace.clear();
    return brain.forcePrank(name, rob.now);
  }
  bool prankRunning() const { return brain.currentPrankName()[0] != 0; }
  uint32_t runPrankToEnd(uint32_t limitMs) {
    while (prankRunning()) {
      tick();
      if (rob.now - forcedAt > limitMs) {
        rob.trace.dump(forcedAt);
        TEST_FAIL_MESSAGE(msg("watchdog: the brain still runs %s after %lu ms",
                              brain.currentPrankName(), (unsigned long)limitMs));
      }
    }
    return rob.now - forcedAt;
  }
  int logIndex(const char* needle, int from = 0) const {
    for (int i = from < 0 ? 0 : from; i < (int)log.size(); ++i) {
      if (log[(size_t)i].find(needle) != std::string::npos) return i;
    }
    return -1;
  }
  bool logged(const char* needle) const { return logIndex(needle) >= 0; }
  void dumpLog() const {
    printf("  log (%u lines):\n", (unsigned)log.size());
    for (const std::string& l : log) printf("    %s\n", l.c_str());
  }
};

std::vector<BrainRig*> g_brains;
BrainRig& newBrain() {
  BrainRig* b = new BrainRig();
  g_brains.push_back(b);
  return *b;
}

}  // namespace

extern "C" {
void setUp(void) {}
void tearDown(void) {
  for (Rig* r : g_rigs) delete r;
  g_rigs.clear();
  for (BrainRig* b : g_brains) delete b;
  g_brains.clear();
  for (Prank* p : g_pranks) delete p;
  g_pranks.clear();
}
}

// ================================================================ registry

static void test_registry_has_valid_pranks(void) {
  MockRobot rob;
  Settings cfg;
  Rng rng;
  rng.next = TestRng::next;
  Brain brain(rob.api, cfg, rng);
  TEST_ASSERT_EQUAL_INT(kPrankCount, registerAllPranks(brain));
  TEST_ASSERT_EQUAL_INT(kPrankCount, brain.prankCount());
  // The chassis pranks exist only on the Full robot; the rest is the same on both.
  TEST_ASSERT_EQUAL_INT(HAS_WHEELS ? 1 : 0, brain.findPrank("cat_mug") != nullptr ? 1 : 0);
  TEST_ASSERT_EQUAL_INT(HAS_WHEELS ? 1 : 0, brain.findPrank("edge_peek") != nullptr ? 1 : 0);
  TEST_ASSERT_EQUAL_INT(HAS_WHEELS ? 1 : 0, brain.findPrank("sneak") != nullptr ? 1 : 0);
  for (const char* n : {"dodge", "phone_vib", "clock", "whisper", "judge", "gift", "no_off"}) {
    TEST_ASSERT_NOT_NULL_MESSAGE(brain.findPrank(n), n);
  }
  // In the Lite build no registered prank asks for wheels.
  for (uint8_t i = 0; i < brain.prankCount(); ++i) {
    if (!HAS_WHEELS) TEST_ASSERT_FALSE_MESSAGE(brain.prank(i)->needsWheels(), brain.prank(i)->name());
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, registerAllPranks(brain), "a second registration must add nothing");

  const size_t titleCap = sizeof(PrankStat::title);
  const size_t nameCap = sizeof(PrankStat::name);
  for (uint8_t i = 0; i < brain.prankCount(); ++i) {
    const Prank* p = brain.prank(i);
    TEST_ASSERT_NOT_NULL(p);
    const char* n = p->name();
    TEST_ASSERT_NOT_NULL(n);
    const size_t len = strlen(n);
    TEST_ASSERT_TRUE_MESSAGE(len >= 1 && len <= 12, msg("name '%s' must be 1..12 characters", n));
    TEST_ASSERT_TRUE(len < nameCap);
    for (size_t k = 0; k < len; ++k) {
      const char ch = n[k];
      const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
      TEST_ASSERT_TRUE_MESSAGE(ok, msg("name '%s' has a character outside [a-z0-9_]", n));
    }
    for (uint8_t j = 0; j < i; ++j) {
      TEST_ASSERT_TRUE_MESSAGE(strcmp(brain.prank(j)->name(), n) != 0, msg("name '%s' is used twice", n));
    }
    const char* t = p->title();
    TEST_ASSERT_NOT_NULL(t);
    TEST_ASSERT_TRUE_MESSAGE(t[0] != 0, msg("prank '%s' has no title", n));
    TEST_ASSERT_TRUE_MESSAGE(strlen(t) < titleCap,
                             msg("title of '%s' is %u bytes, PrankStat::title holds %u", n,
                                 (unsigned)strlen(t), (unsigned)(titleCap - 1)));
    TEST_ASSERT_TRUE(p->reactionWindowMs() > 0);
  }

  // The same through the telemetry the panel reads: nothing is cut.
  brain.begin(1000);
  static Telemetry tm;
  brain.telemetry(tm, 1000);
  TEST_ASSERT_EQUAL_INT(kPrankCount, tm.prankCount);
  for (uint8_t i = 0; i < tm.prankCount; ++i) {
    TEST_ASSERT_EQUAL_STRING(brain.prank(i)->name(), tm.pranks[i].name);
    TEST_ASSERT_EQUAL_STRING(brain.prank(i)->title(), tm.pranks[i].title);
  }
  // Every face caption fits the overlay buffer of the face (47 bytes).
  const char* caps[] = {strings::CAP_SERIOUSLY, strings::CAP_OOPS, strings::CAP_NOT_ME,
                        strings::CAP_OI, strings::CAP_NOPE, strings::CAP_NO_GIFTS, strings::CAP_NY_TODAY};
  for (const char* c : caps) TEST_ASSERT_TRUE(strlen(c) <= 47);
  // The longest New Year countdown caption ("до Нового года 365 дн.") fits too.
  TEST_ASSERT_TRUE(strlen(strings::CAP_NY_PREFIX) + strlen("365 дн.") <= 47);
}

#if HAS_WHEELS
// ================================================================ cat_mug

static void test_cat_mug_pushes_the_mug(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<CatMugPrank>(r, nullptr, false, 90 * kSec);
  ASSERT_ORDER(r, expr(Expression::Scheming), man(Maneuver::GoToEdge), man(Maneuver::AlignEdgeRight),
               man(Maneuver::FollowEdge), manDone(Maneuver::FollowEdge), ges(Gesture::LookAtOwner),
               ges(Gesture::PawWindup), ges(Gesture::PawSwipe), expr(Expression::Evil),
               snd(Sound::EvilLaugh), ges(Gesture::TailWag), anyText(), ges(Gesture::PawRetract),
               expr(Expression::Neutral));
  TEST_ASSERT_EQUAL_STRING(strings::CAP_OOPS, r.rob.trace.textOf(0));
  ASSERT_NEVER(r, snd(Sound::Snort));
  ASSERT_NEVER(r, man(Maneuver::Backward));
  // The beat before the payoff: at least a second of eye contact before the paw moves.
  const uint32_t look = r.times(ges(Gesture::LookAtOwner))[0];
  const uint32_t windup = r.times(ges(Gesture::PawWindup))[0];
  TEST_ASSERT_TRUE(windup - look >= 1000);
  // The mug is gone.
  TEST_ASSERT_TRUE(r.rob.world.raw.tofMm > TOF_OBJECT_MM);
  TEST_ASSERT_TRUE(took < 60 * kSec);
  checkBody(r, "happy path", false);
}

static void test_cat_mug_object_does_not_move(void) {
  Rig& r = newRig();
  playThrough<CatMugPrank>(r, [](Rig& x) { x.rob.desk().objectMovable = false; }, false, 90 * kSec);
  ASSERT_ORDER(r, ges(Gesture::PawSwipe), snd(Sound::Snort), man(Maneuver::Backward),
               expr(Expression::Neutral));
  TEST_ASSERT_EQUAL_INT(1, r.count(expr(Expression::Offended)));
  ASSERT_NEVER(r, snd(Sound::EvilLaugh));
  ASSERT_NEVER(r, expr(Expression::Evil));
  checkBody(r, "object stays", false);
}

static void test_cat_mug_nothing_to_push(void) {
  Rig& r = newRig();
  const uint32_t took =
      playThrough<CatMugPrank>(r, [](Rig& x) { x.rob.desk().objectOnEdge = false; }, false, 90 * kSec);
  ASSERT_ORDER(r, man(Maneuver::FollowEdge), snd(Sound::Snort), man(Maneuver::Backward),
               expr(Expression::Neutral));
  ASSERT_NEVER(r, ges(Gesture::PawSwipe));
  ASSERT_NEVER(r, snd(Sound::EvilLaugh));
  TEST_ASSERT_TRUE(took >= 25 * kSec);      // it really looked for 25 s
  checkBody(r, "no object", false);
}

static void test_cat_mug_maneuver_failures(void) {
  const Maneuver which[] = {Maneuver::GoToEdge, Maneuver::AlignEdgeRight, Maneuver::FollowEdge};
  for (Maneuver m : which) {
    // ...fails while running
    Rig& r = newRig();
    playThrough<CatMugPrank>(r, [m](Rig& x) { x.rob.motion.fail[(int)m] = true; }, false, 60 * kSec);
    ASSERT_ORDER(r, manFailed(m), snd(Sound::Snort), man(Maneuver::Backward), expr(Expression::Neutral));
    ASSERT_NEVER(r, ges(Gesture::PawSwipe));
    checkBody(r, "maneuver failed", false);
    // ...is refused
    Rig& q = newRig();
    playThrough<CatMugPrank>(q, [m](Rig& x) { x.rob.motion.refuse[(int)m] = true; }, false, 60 * kSec);
    ASSERT_ORDER(q, manRefused(m), snd(Sound::Snort), expr(Expression::Neutral));
    ASSERT_NEVER(q, ges(Gesture::PawSwipe));
    checkBody(q, "maneuver refused", false);
  }
  // No wheels at all: over within a few seconds.
  Rig& w = newRig();
  const uint32_t took =
      playThrough<CatMugPrank>(w, [](Rig& x) { x.rob.motion.wheelsEnabled = false; }, false, 10 * kSec);
  TEST_ASSERT_TRUE(took < 5 * kSec);
  TEST_ASSERT_EQUAL_UINT32(0, w.rob.motion.wheelMs);
  checkBody(w, "no wheels", false);
}

static void test_cat_mug_abort(void) {
  abortSweep<CatMugPrank>(nullptr, {0, 20, 1000, 3000, 5000, 8000, 11000, 13000, 14000, 15000, 16000,
                                    17000, 18000, 19000});
  // In the middle of the swipe, the paw out.
  Rig& r = newRig();
  CatMugPrank& p = make<CatMugPrank>();
  r.start(p);
  TEST_ASSERT_TRUE(r.runUntil(ges(Gesture::PawSwipe), 60 * kSec));
  r.runFor(100);
  TEST_ASSERT_FALSE(r.rob.pawRetracted());
  r.abortNow();
  checkBody(r, "abort during the swipe", true);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  // While driving along the edge.
  Rig& q = newRig();
  CatMugPrank& p2 = make<CatMugPrank>();
  q.start(p2);
  TEST_ASSERT_TRUE(q.runUntil(man(Maneuver::FollowEdge), 60 * kSec));
  q.runFor(1000);
  TEST_ASSERT_TRUE(q.rob.motion.motorsBusy());
  q.abortNow();
  q.rob.step();
  TEST_ASSERT_FALSE(q.rob.motion.motorsBusy());
  checkBody(q, "abort while driving", true);
}

static void test_cat_mug_film_and_chaos(void) {
  checkFilmFaster<CatMugPrank>(nullptr, 90 * kSec, 90 * kSec);
  chaos<CatMugPrank>(2 * kMin, 2 * kMin);
}
#endif  // HAS_WHEELS

// ================================================================ smoke_det

static void test_smoke_det_chirps_with_a_straight_face(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<SmokeDetPrank>(r, nullptr, false, 26 * kMin);
  TEST_ASSERT_TRUE(took >= 10 * kMin && took <= 25 * kMin + kSec);
  const std::vector<uint32_t> t = r.times(snd(Sound::SmokeDetector));
  TEST_ASSERT_TRUE_MESSAGE(t.size() >= 3, "too few chirps");
  TEST_ASSERT_TRUE(t[0] >= 60 * kSec);
  for (size_t i = 1; i < t.size(); ++i) {
    TEST_ASSERT_TRUE(t[i] - t[i - 1] >= 60 * kSec);
    TEST_ASSERT_TRUE(t[i] - t[i - 1] <= 180 * kSec + 100);
  }
  // Nothing on the face, no other sound, no movement.
  for (const Rec& rec : r.rob.trace.recs) {
    if (rec.act == Act::Face) TEST_ASSERT_EQUAL_INT((int)Expression::Neutral, rec.value);
    if (rec.act == Act::Sound) TEST_ASSERT_EQUAL_INT((int)Sound::SmokeDetector, rec.value);
  }
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::ManeuverStart));
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Gesture));
  checkBody(r, "happy path", false);
}

static void test_smoke_det_shuts_up_while_the_owner_looks_for_it(void) {
  Rig& r = newRig();
  playThrough<SmokeDetPrank>(r, [](Rig& x) {
    x.rob.world.ownerAt(30 * kSec, true, 40);       // leans in 40 cm
    x.rob.world.ownerAt(200 * kSec, true, 80);      // sits back
  }, false, 26 * kMin);
  const std::vector<uint32_t> t = r.times(snd(Sound::SmokeDetector));
  TEST_ASSERT_TRUE(t.size() >= 1);
  // Paused from 30 s to 200 s, resumes 90 s later, the next chirp is at least 60 s after that.
  TEST_ASSERT_TRUE_MESSAGE(t[0] >= (200 + 90 + 60) * kSec, "chirped while the owner was close");
  checkBody(r, "lean in", false);
}

static void test_smoke_det_owner_who_stays_close_is_the_new_baseline(void) {
  Rig& r = newRig();
  playThrough<SmokeDetPrank>(r, [](Rig& x) { x.rob.world.ownerAt(30 * kSec, true, 40); }, false,
                             26 * kMin);
  const std::vector<uint32_t> t = r.times(snd(Sound::SmokeDetector));
  TEST_ASSERT_TRUE_MESSAGE(t.size() >= 1, "an owner who moved closer silenced the prank for good");
  TEST_ASSERT_TRUE(t[0] >= (30 + 120 + 90 + 60) * kSec);
}

static void test_smoke_det_mug_in_front_of_the_tof(void) {
  Rig& r = newRig();
  playThrough<SmokeDetPrank>(r, [](Rig& x) {
    x.rob.world.raw.tofMm = 100;     // something stands there from the start
    x.rob.publish();
  }, false, 26 * kMin);
  TEST_ASSERT_TRUE(r.count(snd(Sound::SmokeDetector)) >= 3);
  // Without a radar and with a hand in front of the ToF: paused while the hand is there.
  Rig& q = newRig();
  playThrough<SmokeDetPrank>(q, [](Rig& x) {
    x.rob.world.raw.radarOk = false;
    x.rob.publish();
    x.rob.world.tofAt(20 * kSec, 120);
    x.rob.world.tofAt(100 * kSec, TOF_NONE_MM);
  }, false, 26 * kMin);
  const std::vector<uint32_t> t = q.times(snd(Sound::SmokeDetector));
  TEST_ASSERT_TRUE(t.size() >= 1);
  TEST_ASSERT_TRUE(t[0] >= (100 + 90 + 60) * kSec);
  // Something is put in front of the ToF and stays: after two minutes that is furniture.
  Rig& p = newRig();
  playThrough<SmokeDetPrank>(p, [](Rig& x) {
    x.rob.world.raw.radarOk = false;
    x.rob.publish();
    x.rob.world.tofAt(20 * kSec, 120);
  }, false, 26 * kMin);
  const std::vector<uint32_t> u = p.times(snd(Sound::SmokeDetector));
  TEST_ASSERT_TRUE_MESSAGE(u.size() >= 1, "an object in front of the ToF silenced the prank for good");
  TEST_ASSERT_TRUE(u[0] >= (20 + 120 + 90 + 60) * kSec);
}

static void test_smoke_det_abort_film_chaos(void) {
  abortSweep<SmokeDetPrank>(nullptr, {0, 20, 1000, 5000, 9000, 15000, 61000, 200000});
  checkFilmFaster<SmokeDetPrank>(nullptr, 26 * kMin, 30 * kSec);
  chaos<SmokeDetPrank>(26 * kMin, 30 * kSec);
  // Film mode still chirps.
  Rig& r = newRig();
  playThrough<SmokeDetPrank>(r, nullptr, true, 30 * kSec);
  TEST_ASSERT_TRUE(r.count(snd(Sound::SmokeDetector)) >= 3);
}

// ================================================================ near_rhythm

static void test_near_rhythm_ten_beeps_a_gap_and_one_more(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<NearRhythmPrank>(r, nullptr, false, 12 * kMin);
  const std::vector<uint32_t> t = r.times(snd(Sound::Beep));
  TEST_ASSERT_EQUAL_UINT32(11, (uint32_t)t.size());
  for (size_t i = 1; i < 10; ++i) TEST_ASSERT_EQUAL_UINT32(60 * kSec, t[i] - t[i - 1]);
  const uint32_t last = t[10] - t[9];                  // the empty slot, then 20..40 s more
  TEST_ASSERT_TRUE(last >= (60 + 20) * kSec && last <= (60 + 40) * kSec + 100);
  TEST_ASSERT_TRUE(took < 12 * kMin);
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Gesture));
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::ManeuverStart));
  checkBody(r, "happy path", false);
}

static void test_near_rhythm_abort_film_chaos(void) {
  abortSweep<NearRhythmPrank>(nullptr, {0, 20, 1000, 5000, 12000, 61000, 300000, 590000});
  checkFilmFaster<NearRhythmPrank>(nullptr, 12 * kMin, 30 * kSec);
  chaos<NearRhythmPrank>(12 * kMin, 30 * kSec);
  Rig& r = newRig();
  playThrough<NearRhythmPrank>(r, nullptr, true, 30 * kSec);
  TEST_ASSERT_EQUAL_INT(11, r.count(snd(Sound::Beep)));
  // After abort() no beep follows.
  Rig& q = newRig();
  NearRhythmPrank& p = make<NearRhythmPrank>();
  q.start(p);
  q.runFor(90 * kSec);
  const int before = q.count(snd(Sound::Beep));
  q.abortNow();
  q.settle(3 * kMin);
  TEST_ASSERT_EQUAL_INT(before, q.count(snd(Sound::Beep)));
}

// ================================================================ phone_vib

static void test_phone_vib_buzzes_innocently(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<PhoneVibPrank>(r, nullptr, false, 15 * kSec);
#if HAS_WHEELS
  const int bursts = r.count(man(Maneuver::Wiggle));
  TEST_ASSERT_TRUE(bursts >= 2 && bursts <= 3);
  ASSERT_ORDER(r, expr(Expression::Innocent), man(Maneuver::Wiggle), man(Maneuver::Wiggle),
               expr(Expression::Neutral));
  for (const Rec& rec : r.rob.trace.recs) {
    if (rec.act == Act::ManeuverStart) {
      TEST_ASSERT_EQUAL_INT((int)Maneuver::Wiggle, rec.value);
      TEST_ASSERT_TRUE(rec.param >= 300.f && rec.param <= 600.f);
    }
  }
  TEST_ASSERT_TRUE(r.rob.motion.wheelMs <= 3 * 600 + 100);
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Tone));
#else
  // Lite: no wheels at all; the "vibration" is a buzzer hum under a head / ear shiver.
  const Step hum{Act::Tone, PHONE_VIB_BUZZ_HZ};
  const int bursts = r.count(hum);
  TEST_ASSERT_TRUE(bursts >= 2 && bursts <= 3);
  ASSERT_ORDER(r, expr(Expression::Innocent), hum, hum, expr(Expression::Neutral));
  ASSERT_NEVER(r, man(Maneuver::Wiggle));
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::ManeuverStart));
  TEST_ASSERT_EQUAL_UINT32(0, r.rob.motion.wheelMs);
  for (const Rec& rec : r.rob.trace.recs) {
    if (rec.act == Act::Tone) TEST_ASSERT_TRUE(rec.param >= 300.f && rec.param <= 600.f);
  }
  TEST_ASSERT_TRUE(fabsf(r.rob.motion.headPos) < 0.01f);      // back to centre at the end
#endif
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Sound));
  TEST_ASSERT_TRUE(took < 8 * kSec);
  checkBody(r, "happy path", false);
}

#if !HAS_WHEELS
static void test_phone_vib_lite_shivers_the_head(void) {
  Rig& r = newRig();
  PhoneVibPrank& p = make<PhoneVibPrank>();
  r.start(p);
  // During a burst the head is off centre and the ears differ: the shiver is visible.
  bool moved = false, earsDiffer = false;
  for (int i = 0; i < 15 && r.running; ++i) {
    r.tick();
    moved = moved || fabsf(r.rob.motion.headPos) > 0.01f;
    earsDiffer = earsDiffer || fabsf(r.rob.motion.earL - r.rob.motion.earR) > 0.05f;
  }
  TEST_ASSERT_TRUE(moved);
  TEST_ASSERT_TRUE(earsDiffer);
  r.runToEnd(15 * kSec);
  checkBody(r, "lite shiver", false);
}
#endif

#if HAS_WHEELS
static void test_phone_vib_without_wheels(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<PhoneVibPrank>(
      r, [](Rig& x) { x.rob.motion.refuse[(int)Maneuver::Wiggle] = true; }, false, 15 * kSec);
  TEST_ASSERT_TRUE(took < 3 * kSec);
  TEST_ASSERT_EQUAL_UINT32(0, r.rob.motion.wheelMs);
  ASSERT_ORDER(r, expr(Expression::Innocent), expr(Expression::Neutral));
  checkBody(r, "wiggle refused", false);
}
#endif  // HAS_WHEELS

static void test_phone_vib_abort_film_chaos(void) {
  abortSweep<PhoneVibPrank>(nullptr, {0, 20, 100, 200, 300, 500, 700, 900, 1200, 1500, 2000, 2500});
  checkFilmFaster<PhoneVibPrank>(nullptr, 15 * kSec, 15 * kSec);
  chaos<PhoneVibPrank>(15 * kSec, 15 * kSec);
}

// ================================================================ play_dead

static void test_play_dead_scares_the_one_who_leans_in(void) {
  Rig& r = newRig();
  PlayDeadPrank& p = make<PlayDeadPrank>();
  r.rob.world.tofAt(10 * kSec, 120);
  r.start(p);
  r.runFor(5 * kSec);
  // Dead: dark, limp, silent.
  TEST_ASSERT_FALSE(r.rob.face.screenOn);
  TEST_ASSERT_TRUE(r.rob.motion.limp);
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Sound));
  const uint32_t took = r.runToEnd(9 * kMin);
  ASSERT_ORDER(r, screen(false), relaxed(), screen(true), flashed(), expr(Expression::Evil),
               snd(Sound::Scream), ges(Gesture::Bite), snd(Sound::EvilLaugh), ges(Gesture::TailWag),
               expr(Expression::Neutral));
  TEST_ASSERT_TRUE(r.times(snd(Sound::Scream))[0] >= 10 * kSec);
  TEST_ASSERT_TRUE(r.times(snd(Sound::Scream))[0] <= 10 * kSec + 100);
  TEST_ASSERT_TRUE(took < 20 * kSec);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "lean in", false);
}

static void test_play_dead_touch_and_settle_time(void) {
  // A poke works as well.
  Rig& r = newRig();
  playThrough<PlayDeadPrank>(r, [](Rig& x) { x.rob.world.touchBetween(2, 6 * kSec, 6300); }, false,
                             9 * kMin);
  ASSERT_ORDER(r, screen(false), screen(true), snd(Sound::Scream), snd(Sound::EvilLaugh));
  TEST_ASSERT_TRUE(r.times(snd(Sound::Scream))[0] >= 6 * kSec);
  checkBody(r, "touch", false);
  // Nothing fires in the first two seconds after "dying".
  Rig& q = newRig();
  playThrough<PlayDeadPrank>(q, [](Rig& x) {
    x.rob.world.tofAt(300, 100);
    x.rob.world.touchBetween(0, 400, 900);
  }, false, 9 * kMin);
  TEST_ASSERT_TRUE(q.count(snd(Sound::Scream)) == 1);
  TEST_ASSERT_TRUE(q.times(snd(Sound::Scream))[0] >= 2000);
  // Something stood in front of the ToF from the start: that is not the owner leaning in.
  Rig& m = newRig();
  const uint32_t took = playThrough<PlayDeadPrank>(m, [](Rig& x) {
    x.rob.world.raw.tofMm = 100;
    x.rob.publish();
  }, false, 9 * kMin);
  ASSERT_NEVER(m, snd(Sound::Scream));
  TEST_ASSERT_TRUE(took >= 8 * kMin);
}

static void test_play_dead_nobody_comes(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<PlayDeadPrank>(r, nullptr, false, 9 * kMin);
  TEST_ASSERT_TRUE(took >= 8 * kMin && took <= 8 * kMin + 2 * kSec);
  ASSERT_ORDER(r, screen(false), relaxed(), screen(true), expr(Expression::Neutral),
               ges(Gesture::Wake));
  ASSERT_NEVER(r, snd(Sound::Scream));
  ASSERT_NEVER(r, snd(Sound::EvilLaugh));
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "nobody came", false);
}

static void test_play_dead_abort_film_chaos(void) {
  const Setup lean = [](Rig& x) { x.rob.world.tofAt(10 * kSec, 120); };
  abortSweep<PlayDeadPrank>(lean, {0, 20, 1000, 2500, 9000, 10020, 10100, 10500, 11000, 12000, 13500});
  // Aborted while "dead": the screen comes back, the idle face too.
  Rig& r = newRig();
  PlayDeadPrank& p = make<PlayDeadPrank>();
  r.start(p);
  r.runFor(3 * kSec);
  TEST_ASSERT_FALSE(r.rob.face.screenOn);
  r.abortNow();
  TEST_ASSERT_TRUE(r.rob.face.screenOn);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "abort while dead", true);

  checkFilmFaster<PlayDeadPrank>(lean, 9 * kMin, 40 * kSec);
  checkFilmFaster<PlayDeadPrank>(nullptr, 9 * kMin, 40 * kSec);
  chaos<PlayDeadPrank>(9 * kMin, 40 * kSec);
}

#if HAS_WHEELS
// ================================================================ edge_peek

static void test_edge_peek_stares_from_the_edge(void) {
  Rig& r = newRig();
  EdgePeekPrank& p = make<EdgePeekPrank>();
  r.start(p);
  TEST_ASSERT_TRUE(r.runUntil(expr(Expression::Suspicious), 40 * kSec));
  r.runFor(5 * kSec);
  // Nose over the edge: the wheels stand still during the stare.
  TEST_ASSERT_TRUE(r.rob.snap.cliff[0] && r.rob.snap.cliff[1]);
  TEST_ASSERT_FALSE(r.rob.motion.motorsBusy());
  const uint32_t took = r.runToEnd(60 * kSec);
  ASSERT_ORDER(r, man(Maneuver::EdgePeek), manDone(Maneuver::EdgePeek), ges(Gesture::LookAtOwner),
               expr(Expression::Suspicious), expr(Expression::Smug), man(Maneuver::Backward),
               manDone(Maneuver::Backward), expr(Expression::Neutral));
  const uint32_t stare = r.times(expr(Expression::Smug))[0] - r.times(expr(Expression::Suspicious))[0];
  TEST_ASSERT_TRUE(stare >= 10 * kSec && stare <= 20 * kSec + 100);
  const int back = r.rob.trace.find(man(Maneuver::Backward));
  TEST_ASSERT_EQUAL_FLOAT(4.0f, r.rob.trace.recs[(size_t)back].param);
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Sound));          // a silent prank
  TEST_ASSERT_FALSE(r.rob.world.raw.cliff[0]);                         // back on the desk
  TEST_ASSERT_TRUE(took < 40 * kSec);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "happy path", false);
}

static void test_edge_peek_failures(void) {
  // No edge found.
  Rig& r = newRig();
  playThrough<EdgePeekPrank>(r, [](Rig& x) { x.rob.desk().edgeReachable = false; }, false, 60 * kSec);
  ASSERT_ORDER(r, manFailed(Maneuver::EdgePeek), man(Maneuver::Backward), expr(Expression::Neutral));
  ASSERT_NEVER(r, expr(Expression::Suspicious));
  ASSERT_NEVER(r, expr(Expression::Smug));
  checkBody(r, "no edge", false);
  // Wheels refuse everything.
  Rig& q = newRig();
  const uint32_t took = playThrough<EdgePeekPrank>(
      q, [](Rig& x) { x.rob.motion.wheelsEnabled = false; }, false, 60 * kSec);
  TEST_ASSERT_TRUE(took < 5 * kSec);
  ASSERT_NEVER(q, expr(Expression::Smug));
  checkBody(q, "no wheels", false);
  // The retreat fails (rear sensor over a void): it ends anyway, wheels stopped.
  Rig& b = newRig();
  playThrough<EdgePeekPrank>(b, [](Rig& x) { x.rob.motion.fail[(int)Maneuver::Backward] = true; },
                             false, 60 * kSec);
  ASSERT_ORDER(b, expr(Expression::Suspicious), man(Maneuver::Backward),
               manFailed(Maneuver::Backward), expr(Expression::Neutral));
  checkBody(b, "retreat failed", false);
}

static void test_edge_peek_abort_film_chaos(void) {
  abortSweep<EdgePeekPrank>(nullptr, {0, 20, 1000, 2900, 3100, 3500, 5000, 9000, 14000, 19000, 24000});
  checkFilmFaster<EdgePeekPrank>(nullptr, 60 * kSec, 60 * kSec);
  chaos<EdgePeekPrank>(90 * kSec, 90 * kSec);
}
#endif  // HAS_WHEELS

// ================================================================ stare

static void test_stare_does_not_blink(void) {
  Rig& r = newRig();
  StarePrank& p = make<StarePrank>();
  r.start(p);
  r.runFor(20 * kSec);
  TEST_ASSERT_TRUE(r.running);
  TEST_ASSERT_FALSE(r.rob.face.idle);                   // no glances, no blinking
  TEST_ASSERT_EQUAL_INT((int)Expression::Neutral, (int)r.rob.face.cur);
  const uint32_t took = r.runToEnd(100 * kSec);
  TEST_ASSERT_TRUE(took >= 40 * kSec + 2 * kSec && took <= 90 * kSec + 2 * kSec + 100);
  ASSERT_ORDER(r, ges(Gesture::LookAtOwner), ges(Gesture::LookAway), snd(Sound::Sigh));
  TEST_ASSERT_EQUAL_INT(0, r.rob.face.blinks);
  TEST_ASSERT_TRUE(r.times(ges(Gesture::LookAway))[0] >= 40 * kSec);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::ManeuverStart));
  checkBody(r, "happy path", false);
}

static void test_stare_is_silent_in_quiet_hours(void) {
  Rig& r = newRig();
  playThrough<StarePrank>(r, [](Rig& x) { x.quietHours = true; }, false, 100 * kSec);
  ASSERT_ORDER(r, ges(Gesture::LookAtOwner), ges(Gesture::LookAway));
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Sound));
}

static void test_stare_abort_film_chaos(void) {
  abortSweep<StarePrank>(nullptr, {0, 20, 1000, 8000, 20000, 39000, 41000});
  Rig& r = newRig();
  StarePrank& p = make<StarePrank>();
  r.start(p);
  r.runFor(5 * kSec);
  r.abortNow();
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkFilmFaster<StarePrank>(nullptr, 100 * kSec, 10 * kSec);
  chaos<StarePrank>(100 * kSec, 10 * kSec);
}

// ================================================================ dodge

namespace {
// A hand comes at the robot at `at` and is withdrawn 1.5 s later.
void handAt(Rig& x, uint32_t at) {
  x.rob.world.tofRamp(at, at + 600, 400, 100);
  x.rob.world.tofAt(at + 1500, TOF_NONE_MM);
}
}  // namespace

static void test_dodge_jumps_back_from_the_hand(void) {
  Rig& r = newRig();
#if HAS_WHEELS
  const uint32_t took = playThrough<DodgePrank>(r, [](Rig& x) { handAt(x, 5 * kSec); }, false, 6 * kMin);
  TEST_ASSERT_EQUAL_INT(1, r.count(man(Maneuver::Dodge)));
  ASSERT_ORDER(r, expr(Expression::Mocking), snd(Sound::Raspberry), ges(Gesture::TailFlick),
               man(Maneuver::Dodge), manDone(Maneuver::Dodge), expr(Expression::Neutral));
  const uint32_t at = r.times(man(Maneuver::Dodge))[0];
#else
  // Lite: the same face and sound, but the head jerks away instead of the wheels.
  DodgePrank& p = make<DodgePrank>();
  r.ownerHeading = 30;                        // the owner sits a little to the right
  handAt(r, 5 * kSec);
  r.start(p);
  TEST_ASSERT_TRUE(r.runUntil(snd(Sound::Raspberry), 10 * kSec));
  r.runFor(40);
  TEST_ASSERT_TRUE_MESSAGE(fabsf(r.rob.motion.headPos) > 0.5f, "the head did not jerk");
  TEST_ASSERT_TRUE(r.rob.motion.headPos < 0);     // away from the owner's side
  TEST_ASSERT_TRUE(r.rob.motion.earL < 0.05f && r.rob.motion.earR < 0.05f);   // ears flat
  const uint32_t took = r.runToEnd(6 * kMin);
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::ManeuverStart));
  ASSERT_ORDER(r, expr(Expression::Mocking), snd(Sound::Raspberry), ges(Gesture::TailFlick),
               expr(Expression::Neutral));
  TEST_ASSERT_TRUE(fabsf(r.rob.motion.headPos) < 0.01f);
  const uint32_t at = r.times(snd(Sound::Raspberry))[0];
#endif
  TEST_ASSERT_TRUE(at >= 5 * kSec && at <= 5 * kSec + 800);
  TEST_ASSERT_TRUE(took >= 3 * kMin && took <= 5 * kMin + 5 * kSec);
  checkBody(r, "one hand", false);
}

static void test_dodge_at_most_five_times(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<DodgePrank>(r, [](Rig& x) {
    for (uint32_t i = 0; i < 8; ++i) handAt(x, 5 * kSec + i * 10 * kSec);
  }, false, 6 * kMin);
#if HAS_WHEELS
  TEST_ASSERT_EQUAL_INT(5, r.count(man(Maneuver::Dodge)));
#else
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::ManeuverStart));
#endif
  TEST_ASSERT_EQUAL_INT(5, r.count(snd(Sound::Raspberry)));
  TEST_ASSERT_EQUAL_INT(5, r.count(expr(Expression::Mocking)));
  TEST_ASSERT_TRUE_MESSAGE(took < 60 * kSec, "the prank must end after the fifth dodge");
  checkBody(r, "five hands", false);
}

static void test_dodge_no_hand_and_no_wheels(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<DodgePrank>(r, nullptr, false, 6 * kMin);
  TEST_ASSERT_TRUE(took >= 3 * kMin && took <= 5 * kMin + kSec);
  ASSERT_NEVER(r, man(Maneuver::Dodge));
  ASSERT_NEVER(r, snd(Sound::Raspberry));
  checkBody(r, "no hand", false);
  // A hand that rests in front of the robot from the start is not an approach.
  Rig& s = newRig();
  playThrough<DodgePrank>(s, [](Rig& x) {
    x.rob.world.raw.tofMm = 150;
    x.rob.publish();
  }, false, 6 * kMin);
  ASSERT_NEVER(s, man(Maneuver::Dodge));
  ASSERT_NEVER(s, snd(Sound::Raspberry));
#if HAS_WHEELS
  // The maneuver is refused or fails: it still mocks, and still ends.
  for (int k = 0; k < 2; ++k) {
    Rig& q = newRig();
    playThrough<DodgePrank>(q, [k](Rig& x) {
      if (k == 0) x.rob.motion.refuse[(int)Maneuver::Dodge] = true;
      else x.rob.motion.fail[(int)Maneuver::Dodge] = true;
      handAt(x, 5 * kSec);
    }, false, 6 * kMin);
    ASSERT_ORDER(q, expr(Expression::Mocking), snd(Sound::Raspberry), expr(Expression::Neutral));
    checkBody(q, "dodge refused / failed", false);
  }
#endif
}

static void test_dodge_abort_film_chaos(void) {
  const Setup hand = [](Rig& x) { handAt(x, 5 * kSec); };
  abortSweep<DodgePrank>(hand, {0, 20, 1000, 4000, 5400, 5600, 5800, 6200, 7000, 9000, 30000});
  Rig& r = newRig();
  DodgePrank& p = make<DodgePrank>();
  handAt(r, 5 * kSec);
  r.start(p);
#if HAS_WHEELS
  TEST_ASSERT_TRUE(r.runUntil(man(Maneuver::Dodge), 10 * kSec));
  r.runFor(100);
  TEST_ASSERT_TRUE(r.rob.motion.motorsBusy());
  r.abortNow();
  r.rob.step();
  TEST_ASSERT_FALSE(r.rob.motion.motorsBusy());
#else
  TEST_ASSERT_TRUE(r.runUntil(snd(Sound::Raspberry), 10 * kSec));
  r.runFor(100);
  TEST_ASSERT_TRUE(fabsf(r.rob.motion.headPos) > 0.5f);
  r.abortNow();
  r.rob.step();
  TEST_ASSERT_TRUE(fabsf(r.rob.motion.headPos) < 0.01f);   // abort() brings the head back
#endif
  checkBody(r, "abort in the jump", true);
  checkFilmFaster<DodgePrank>(hand, 6 * kMin, 70 * kSec);
  chaos<DodgePrank>(6 * kMin, 70 * kSec);
}

// ================================================================ echo

static void test_echo_answers_three_claps_with_three_beeps(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<EchoPrank>(r, [](Rig& x) {
    x.rob.world.clapAt(5000);
    x.rob.world.clapAt(5500);
    x.rob.world.clapAt(6000);
    x.rob.world.clapAt(20000);      // and a single one later
  }, false, 6 * kMin);
  const std::vector<uint32_t> t = r.times(snd(Sound::Beep));
  if (t.size() != 4) r.rob.trace.dump(r.startedAt);
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(4, (uint32_t)t.size(), "3 claps then 1 clap must give 3 + 1 beeps");
  TEST_ASSERT_TRUE_MESSAGE(t[0] >= 6000 + 400, "the answer comes 400 ms after the last clap");
  TEST_ASSERT_TRUE(t[2] <= 9000);
  TEST_ASSERT_TRUE(t[3] >= 20000 + 400 && t[3] <= 22500);
  ASSERT_ORDER(r, expr(Expression::Mocking), snd(Sound::Beep), snd(Sound::Beep), snd(Sound::Beep),
               expr(Expression::Neutral));
  ASSERT_NEVER(r, snd(Sound::BlaBla));
  TEST_ASSERT_TRUE(took >= 5 * kMin && took <= 5 * kMin + 3 * kSec);
  checkBody(r, "claps", false);
}

static void test_echo_mocks_shouting(void) {
  Rig& r = newRig();
  playThrough<EchoPrank>(r, [](Rig& x) { x.rob.world.shoutBetween(5000, 6200); }, false, 6 * kMin);
  if (r.count(snd(Sound::Beep)) != 0 || r.count(snd(Sound::BlaBla)) != 1) r.rob.trace.dump(r.startedAt);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, r.count(snd(Sound::Beep)), "a shout is not a clap");
  TEST_ASSERT_EQUAL_INT(1, r.count(snd(Sound::BlaBla)));
  ASSERT_ORDER(r, snd(Sound::BlaBla), ges(Gesture::Yap), expr(Expression::Mocking),
               expr(Expression::Neutral));
  const uint32_t at = r.times(snd(Sound::BlaBla))[0];
  TEST_ASSERT_TRUE(at >= 5000 + 250 && at <= 6200);
  checkBody(r, "shout", false);
}

static void test_echo_silence(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<EchoPrank>(r, nullptr, false, 6 * kMin);
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Sound));
  ASSERT_NEVER(r, expr(Expression::Mocking));
  TEST_ASSERT_TRUE(took >= 5 * kMin && took <= 5 * kMin + kSec);
  checkBody(r, "silence", false);
}

static void test_echo_abort_film_chaos(void) {
  const Setup claps = [](Rig& x) {
    x.rob.world.clapAt(5000);
    x.rob.world.clapAt(5500);
    x.rob.world.shoutBetween(12000, 13500);
  };
  abortSweep<EchoPrank>(claps, {0, 20, 1000, 5100, 5600, 6300, 6700, 7000, 12500, 13000, 20000});
  // Aborted between two beeps: no more beeps.
  Rig& r = newRig();
  EchoPrank& p = make<EchoPrank>();
  r.rob.world.clapAt(5000);
  r.rob.world.clapAt(5500);
  r.rob.world.clapAt(6000);
  r.start(p);
  TEST_ASSERT_TRUE(r.runUntil(snd(Sound::Beep), 10 * kSec));
  r.abortNow();
  r.settle(3 * kSec);
  TEST_ASSERT_EQUAL_INT(1, r.count(snd(Sound::Beep)));
  checkFilmFaster<EchoPrank>(claps, 6 * kMin, 70 * kSec);
  chaos<EchoPrank>(6 * kMin, 70 * kSec);
}

// ================================================================ mimic

static void test_mimic_yaps_while_the_owner_talks(void) {
  Rig& r = newRig();
  const uint32_t took =
      playThrough<MimicPrank>(r, [](Rig& x) { x.rob.world.talkBetween(3000, 9000); }, false, 6 * kMin);
  ASSERT_ORDER(r, expr(Expression::Mocking), ges(Gesture::Yap), snd(Sound::BlaBla),
               expr(Expression::Neutral));
  const std::vector<uint32_t> bla = r.times(snd(Sound::BlaBla));
  if (bla.size() < 2) r.rob.trace.dump(r.startedAt);
  TEST_ASSERT_TRUE_MESSAGE(bla.size() >= 2, "six seconds of talking must be mocked more than once");
  TEST_ASSERT_TRUE(bla[0] >= 3000 && bla[0] <= 3100);
  for (uint32_t t : bla) TEST_ASSERT_TRUE_MESSAGE(t <= 9000 + 100, "mocking after the owner stopped");
  // The mocking face stays on while they talk and drops soon after they stop.
  const int mock = r.rob.trace.find(expr(Expression::Mocking));
  const int neutral = r.rob.trace.find(expr(Expression::Neutral), mock);
  const uint32_t dropped = r.rel(r.rob.trace.recs[(size_t)neutral].t);
  if (dropped < 9000) r.rob.trace.dump(r.startedAt);
  TEST_ASSERT_TRUE_MESSAGE(dropped >= 9000, "the mocking face dropped while the owner still talked");
  TEST_ASSERT_TRUE(dropped <= 9000 + 3500);
  TEST_ASSERT_TRUE(took >= 5 * kMin && took <= 5 * kMin + 3 * kSec);
  checkBody(r, "talking", false);
}

static void test_mimic_does_not_yap_along_for_ever(void) {
  Rig& r = newRig();
  const uint32_t took =
      playThrough<MimicPrank>(r, [](Rig& x) { x.rob.world.talkBetween(1000, 10 * kMin); }, false, 6 * kMin);
  TEST_ASSERT_TRUE(r.count(expr(Expression::Mocking)) <= 8);          // at most 8 episodes
  TEST_ASSERT_TRUE(r.count(expr(Expression::Mocking)) >= 2);
  TEST_ASSERT_TRUE_MESSAGE(took < 3 * kMin, "eight episodes of at most 8 s each");
  // One episode never lasts longer than 8 s.
  const std::vector<uint32_t> on = r.times(expr(Expression::Mocking));
  for (uint32_t t : on) {
    uint32_t off = 0;
    for (const Rec& rec : r.rob.trace.recs) {
      if (rec.act == Act::Face && rec.value == (int)Expression::Neutral && r.rel(rec.t) > t) {
        off = r.rel(rec.t);
        break;
      }
    }
    TEST_ASSERT_TRUE(off != 0);
    TEST_ASSERT_TRUE(off - t <= 8000 + 100);
  }
  checkBody(r, "endless talk", false);
}

static void test_mimic_silence(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<MimicPrank>(r, nullptr, false, 6 * kMin);
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Sound));
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Gesture));
  TEST_ASSERT_TRUE(took >= 5 * kMin && took <= 5 * kMin + kSec);
  checkBody(r, "silence", false);
}

static void test_mimic_abort_film_chaos(void) {
  const Setup talk = [](Rig& x) { x.rob.world.talkBetween(3000, 9000); };
  abortSweep<MimicPrank>(talk, {0, 20, 1000, 3100, 3500, 4000, 5000, 7000, 9500, 12000, 30000});
  checkFilmFaster<MimicPrank>(talk, 6 * kMin, 70 * kSec);
  chaos<MimicPrank>(6 * kMin, 70 * kSec);
}

// ================================================================ fake_notif

static void test_fake_notif_dings_in_a_quiet_room(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<FakeNotifPrank>(r, nullptr, false, 11 * kMin);
  const std::vector<uint32_t> t = r.times(snd(Sound::Notification));
  TEST_ASSERT_TRUE(t.size() >= 2 && t.size() <= 4);
  TEST_ASSERT_TRUE(t[0] >= 5000 + MIC_QUIET_MS);
  for (size_t i = 1; i < t.size(); ++i) TEST_ASSERT_TRUE(t[i] - t[i - 1] >= 90 * kSec);
  TEST_ASSERT_EQUAL_INT((int)t.size(), r.count(expr(Expression::Innocent)));
  ASSERT_ORDER(r, snd(Sound::Notification), expr(Expression::Innocent), expr(Expression::Neutral));
  TEST_ASSERT_EQUAL_INT((int)t.size(), r.rob.trace.countAct(Act::Sound));
  TEST_ASSERT_TRUE(took <= 10 * kMin + kSec);
  checkBody(r, "quiet room", false);
}

static void test_fake_notif_waits_for_the_right_moment(void) {
  // A noisy room, a restless owner, nobody there: no ding, and it gives up after ten minutes.
  const Setup cases[] = {
      [](Rig& x) { x.rob.world.talkBetween(0, 11 * kMin); },
      [](Rig& x) { x.rob.world.owner(true, 80, true); x.rob.publish(); },
      [](Rig& x) { x.rob.world.owner(false); x.rob.publish(); },
  };
  for (const Setup& s : cases) {
    Rig& r = newRig();
    const uint32_t took = playThrough<FakeNotifPrank>(r, s, false, 11 * kMin);
    ASSERT_NEVER(r, snd(Sound::Notification));
    TEST_ASSERT_TRUE(took >= 10 * kMin && took <= 10 * kMin + kSec);
    checkBody(r, "no moment", false);
  }
  // The room falls silent at 60 s: the ding needs three quiet seconds first.
  Rig& r = newRig();
  playThrough<FakeNotifPrank>(r, [](Rig& x) { x.rob.world.talkBetween(0, 60 * kSec); }, false, 11 * kMin);
  TEST_ASSERT_TRUE(r.count(snd(Sound::Notification)) >= 1);
  TEST_ASSERT_TRUE(r.times(snd(Sound::Notification))[0] >= 60 * kSec + MIC_QUIET_MS);
}

static void test_fake_notif_abort_film_chaos(void) {
  abortSweep<FakeNotifPrank>(nullptr, {0, 20, 1000, 4000, 9000, 20000, 43100, 44000, 60000});
  checkFilmFaster<FakeNotifPrank>(nullptr, 11 * kMin, 40 * kSec);
  chaos<FakeNotifPrank>(11 * kMin, 40 * kSec);
  Rig& r = newRig();
  playThrough<FakeNotifPrank>(r, nullptr, true, 40 * kSec);
  TEST_ASSERT_TRUE(r.count(snd(Sound::Notification)) >= 2);
}

#if HAS_WHEELS
// ================================================================ sneak

namespace {
void ownerAway(Rig& x) {
  x.rob.world.owner(false);
  x.rob.world.raw.heading = 120;          // the robot was turned away from the chair
  x.rob.publish();
}
}  // namespace

static void test_sneak_moves_while_nobody_watches(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<SneakPrank>(r, ownerAway, false, 4 * kMin);
  ASSERT_ORDER(r, expr(Expression::Bored), expr(Expression::Scheming), man(Maneuver::Wander),
               manDone(Maneuver::Wander), man(Maneuver::TurnToHeading),
               manDone(Maneuver::TurnToHeading), ges(Gesture::EarsUp), expr(Expression::Innocent));
  const Rec& w = r.rob.trace.recs[(size_t)r.rob.trace.find(man(Maneuver::Wander))];
  TEST_ASSERT_TRUE(r.rel(w.t) >= 2 * kMin && r.rel(w.t) <= 2 * kMin + 100);
  TEST_ASSERT_TRUE(w.param >= 15.f && w.param <= 40.f);
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 0.0f, r.rob.world.raw.heading);      // facing the chair again
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Sound));          // silent
  TEST_ASSERT_TRUE(took <= 2 * kMin + 40 * kSec + 5 * kSec);
  checkBody(r, "happy path", false);
}

static void test_sneak_owner_comes_back(void) {
  // Before anything happened.
  Rig& a = newRig();
  const uint32_t tookA = playThrough<SneakPrank>(a, [](Rig& x) {
    ownerAway(x);
    x.rob.world.ownerAt(60 * kSec, true, 90);
  }, false, 4 * kMin);
  TEST_ASSERT_EQUAL_INT(0, a.rob.trace.countAct(Act::ManeuverStart));
  TEST_ASSERT_TRUE(tookA >= 60 * kSec && tookA <= 60 * kSec + 100);
  TEST_ASSERT_EQUAL_INT((int)Expression::Neutral, (int)a.rob.face.cur);
  checkBody(a, "back early", false);
  // Caught in the middle of the move: stops dead, innocent.
  Rig& b = newRig();
  const uint32_t tookB = playThrough<SneakPrank>(b, [](Rig& x) {
    ownerAway(x);
    x.rob.world.ownerAt(2 * kMin + 5 * kSec, true, 90);
  }, false, 4 * kMin);
  ASSERT_ORDER(b, man(Maneuver::Wander), Step{Act::MotionStop, 0}, expr(Expression::Innocent));
  ASSERT_NEVER(b, man(Maneuver::TurnToHeading));
  TEST_ASSERT_TRUE(tookB <= 2 * kMin + 5 * kSec + 100);
  b.rob.step();
  TEST_ASSERT_FALSE(b.rob.motion.motorsBusy());
  checkBody(b, "caught", false);
  // The owner is there from the start (scheduled by mistake): nothing moves.
  Rig& c = newRig();
  const uint32_t tookC = playThrough<SneakPrank>(c, nullptr, false, 4 * kMin);
  TEST_ASSERT_TRUE(tookC < kSec);
  TEST_ASSERT_EQUAL_INT(0, c.rob.trace.countAct(Act::ManeuverStart));
}

static void test_sneak_maneuver_failures(void) {
  Rig& r = newRig();
  playThrough<SneakPrank>(r, [](Rig& x) {
    ownerAway(x);
    x.rob.motion.fail[(int)Maneuver::Wander] = true;
  }, false, 4 * kMin);
  ASSERT_ORDER(r, manFailed(Maneuver::Wander), man(Maneuver::TurnToHeading), expr(Expression::Innocent));
  checkBody(r, "wander failed", false);
  Rig& q = newRig();
  playThrough<SneakPrank>(q, [](Rig& x) {
    ownerAway(x);
    x.rob.motion.refuse[(int)Maneuver::Wander] = true;
  }, false, 4 * kMin);
  ASSERT_ORDER(q, manRefused(Maneuver::Wander), expr(Expression::Innocent));
  checkBody(q, "wander refused", false);
  Rig& t = newRig();
  playThrough<SneakPrank>(t, [](Rig& x) {
    ownerAway(x);
    x.rob.motion.fail[(int)Maneuver::TurnToHeading] = true;
  }, false, 4 * kMin);
  ASSERT_ORDER(t, manFailed(Maneuver::TurnToHeading), expr(Expression::Innocent));
  checkBody(t, "turn failed", false);
}

static void test_sneak_abort_film_chaos(void) {
  abortSweep<SneakPrank>(ownerAway, {0, 20, 1000, 3100, 5000, 9000, 60000, 121000, 125000, 140000});
  Rig& r = newRig();
  SneakPrank& p = make<SneakPrank>();
  ownerAway(r);
  r.start(p);
  TEST_ASSERT_TRUE(r.runUntil(man(Maneuver::Wander), 3 * kMin));
  r.runFor(2000);
  TEST_ASSERT_TRUE(r.rob.motion.motorsBusy());
  r.abortNow();
  r.rob.step();
  TEST_ASSERT_FALSE(r.rob.motion.motorsBusy());
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "abort while wandering", true);
  checkFilmFaster<SneakPrank>(ownerAway, 4 * kMin, 30 * kSec);
  // In film mode the operator stands next to the robot: it still performs.
  Rig& f = newRig();
  playThrough<SneakPrank>(f, nullptr, true, 30 * kSec);
  ASSERT_ORDER(f, man(Maneuver::Wander), man(Maneuver::TurnToHeading), expr(Expression::Innocent));
  chaos<SneakPrank>(4 * kMin, 30 * kSec);
}
#endif  // HAS_WHEELS

// ================================================================ no_off

namespace {
void twoMorePresses(Rig& x) {
  x.rob.world.pressAt(1500);
  x.rob.world.pressAt(6000);
}
}  // namespace

static void test_no_off_three_presses(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<NoOffPrank>(r, twoMorePresses, false, 2 * kMin);
  ASSERT_ORDER(r, expr(Expression::Innocent), anyText(), ges(Gesture::HeadShake),
               screen(false), screen(true), expr(Expression::Smug), anyText(), snd(Sound::Hehe),
               screen(false), relaxed(), screen(true), expr(Expression::Evil), snd(Sound::Beep),
               expr(Expression::Neutral));
  TEST_ASSERT_EQUAL_STRING(strings::CAP_SERIOUSLY, r.rob.trace.textOf(0));
  TEST_ASSERT_EQUAL_STRING(strings::CAP_NOPE, r.rob.trace.textOf(1));
  const std::vector<uint32_t> off = r.times(screen(false));
  const std::vector<uint32_t> on = r.times(screen(true));
  TEST_ASSERT_EQUAL_UINT32(2, (uint32_t)off.size());
  TEST_ASSERT_EQUAL_UINT32(2, (uint32_t)on.size());
  TEST_ASSERT_UINT32_WITHIN(60, 2000, on[0] - off[0]);        // second press: dark for 2 s
  TEST_ASSERT_UINT32_WITHIN(60, 40000, on[1] - off[1]);       // third press: "off" for 40 s
  TEST_ASSERT_EQUAL_INT(1, r.count(snd(Sound::Beep)));
  TEST_ASSERT_TRUE(took < 60 * kSec);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "three presses", false);
}

static void test_no_off_owner_gives_up(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<NoOffPrank>(r, nullptr, false, 2 * kMin);
  ASSERT_ORDER(r, expr(Expression::Innocent), anyText(), ges(Gesture::HeadShake),
               expr(Expression::Neutral));
  ASSERT_NEVER(r, screen(false));
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Sound));
  TEST_ASSERT_TRUE(took >= 30 * kSec && took <= 31 * kSec);
  checkBody(r, "gave up", false);
  // The press that summoned the prank is still held: it does not count twice.
  Rig& h = newRig();
  playThrough<NoOffPrank>(h, [](Rig& x) {
    x.rob.world.raw.fakeButton = true;
    x.rob.publish();
    x.rob.world.at(250, [](SensorSnapshot& s) { s.fakeButton = false; });
  }, false, 2 * kMin);
  ASSERT_NEVER(h, screen(false));
  // A bounce right after the start is ignored as well.
  Rig& b = newRig();
  playThrough<NoOffPrank>(b, [](Rig& x) { x.rob.world.pressAt(100, 100); }, false, 2 * kMin);
  ASSERT_NEVER(b, screen(false));
}

static void test_no_off_impatient_owner(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<NoOffPrank>(r, [](Rig& x) {
    x.rob.world.pressAt(1000);
    x.rob.world.pressAt(1500);      // in the dark: straight to the fake off
    x.rob.world.pressAt(5000);      // and once more: the payoff comes sooner
  }, false, 2 * kMin);
  ASSERT_ORDER(r, screen(false), relaxed(), screen(true), expr(Expression::Evil), snd(Sound::Beep),
               expr(Expression::Neutral));
  ASSERT_NEVER(r, snd(Sound::Hehe));
  TEST_ASSERT_TRUE(took < 10 * kSec);
  checkBody(r, "impatient", false);
}

static void test_no_off_abort_film_chaos(void) {
  abortSweep<NoOffPrank>(twoMorePresses, {0, 20, 1000, 1600, 2500, 3600, 5000, 6100, 7000, 20000, 46100, 47000});
  Rig& r = newRig();
  NoOffPrank& p = make<NoOffPrank>();
  twoMorePresses(r);
  r.start(p);
  r.runFor(10 * kSec);
  TEST_ASSERT_FALSE(r.rob.face.screenOn);           // the fake off
  r.abortNow();
  TEST_ASSERT_TRUE(r.rob.face.screenOn);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "abort in the fake off", true);
  checkFilmFaster<NoOffPrank>(twoMorePresses, 2 * kMin, 30 * kSec);
  checkFilmFaster<NoOffPrank>(nullptr, 2 * kMin, 30 * kSec);
  chaos<NoOffPrank>(10 * kMin, 10 * kMin);
}

// ================================================================ clock

static void test_clock_counts_down_and_nothing_happens(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<ClockPrank>(r, nullptr, false, 90 * kSec);
  // 10..0 = eleven digits with a tick each, then the digits go away and the face is innocence.
  TEST_ASSERT_EQUAL_INT(CLOCK_COUNT_FROM + 1, r.count(snd(Sound::Tick)));
  TEST_ASSERT_EQUAL_INT(CLOCK_COUNT_FROM + 2, r.rob.trace.countAct(Act::Text));   // + the clearing ""
  TEST_ASSERT_EQUAL_STRING("10", r.rob.trace.textOf(0));
  TEST_ASSERT_EQUAL_STRING("0", r.rob.trace.textOf(CLOCK_COUNT_FROM));
  TEST_ASSERT_EQUAL_STRING("", r.rob.trace.textOf(CLOCK_COUNT_FROM + 1));
  ASSERT_ORDER(r, ges(Gesture::LookAtOwner), expr(Expression::Scheming), snd(Sound::Tick),
               snd(Sound::Tick), expr(Expression::Innocent), ges(Gesture::EarsUp), expr(Expression::Neutral));
  // The ticks come one second apart.
  const std::vector<uint32_t> ticks = r.times(snd(Sound::Tick));
  for (size_t i = 1; i < ticks.size(); ++i) {
    TEST_ASSERT_UINT32_WITHIN(40, CLOCK_TICK_MS, ticks[i] - ticks[i - 1]);
  }
  // Nothing else happened: no scream, no flash, no maneuver, no other sound.
  TEST_ASSERT_EQUAL_INT(CLOCK_COUNT_FROM + 1, r.rob.trace.countAct(Act::Sound));
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::Flash));
  TEST_ASSERT_EQUAL_INT(0, r.rob.trace.countAct(Act::ManeuverStart));
  TEST_ASSERT_TRUE(took >= 10 * kSec + 11 * kSec && took <= 60 * kSec + 20 * kSec);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "false alarm", false);
}

static void test_clock_needs_the_owner_in_view(void) {
  Rig& r = newRig();
  ClockPrank& p = make<ClockPrank>();
  const auto score = [&]() { Ctx c = r.ctx(); return p.score(c); };
  TEST_ASSERT_TRUE(score() > 0);
  r.rob.world.owner(false);
  r.rob.publish();
  TEST_ASSERT_EQUAL_FLOAT(0.f, score());
  r.rob.world.owner(true, 400);                 // too far to read the digits
  r.rob.publish();
  TEST_ASSERT_EQUAL_FLOAT(0.f, score());
  r.rob.world.owner(true, 80);
  r.rob.publish();
  r.quietHours = true;                          // the ticks are noise
  TEST_ASSERT_EQUAL_FLOAT(0.f, score());
}

static void test_clock_abort_film_chaos(void) {
  abortSweep<ClockPrank>(nullptr, {0, 20, 2000, 9000, 12000, 15000, 20000, 30000, 60000, 75000});
  // After an abort in the middle of the countdown the digits are gone.
  Rig& r = newRig();
  ClockPrank& p = make<ClockPrank>();
  r.start(p);
  TEST_ASSERT_TRUE(r.runUntil(snd(Sound::Tick), 70 * kSec));
  r.runFor(2500);
  r.abortNow();
  TEST_ASSERT_EQUAL_STRING("", r.rob.face.lastText);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "abort mid-count", true);
  // Film mode counts from 3 and waits a second instead of up to a minute.
  Rig& f = newRig();
  const uint32_t film = playThrough<ClockPrank>(f, nullptr, true, 30 * kSec);
  TEST_ASSERT_EQUAL_INT(CLOCK_COUNT_FILM_FROM + 1, f.count(snd(Sound::Tick)));
  TEST_ASSERT_TRUE(film < 10 * kSec);
  checkFilmFaster<ClockPrank>(nullptr, 90 * kSec, 30 * kSec);
  chaos<ClockPrank>(90 * kSec, 30 * kSec);
}

// ================================================================ whisper

static void test_whisper_mumbles_and_hushes_when_caught(void) {
  Rig& r = newRig();
  WhisperPrank& p = make<WhisperPrank>();
  r.start(p);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, WHISPER_VOLUME, r.rob.audio.volume);   // barely audible
  TEST_ASSERT_TRUE(r.runUntil(snd(Sound::BlaBla), 30 * kSec));
  // The owner leans in to make it out: silence at once, innocent face.
  r.runFor(200);
  r.rob.world.raw.tofMm = 120;
  r.rob.publish();
  r.tick();
  r.tick();
  TEST_ASSERT_EQUAL_INT(1, r.rob.trace.countAct(Act::AudioStop));
  TEST_ASSERT_EQUAL_INT((int)Expression::Innocent, (int)r.rob.face.cur);
  TEST_ASSERT_FALSE(r.rob.audio.busy());
  r.rob.world.raw.tofMm = TOF_NONE_MM;
  r.rob.publish();
  const uint32_t took = r.runToEnd(6 * kMin);
  const int mumbles = r.count(snd(Sound::BlaBla));
  TEST_ASSERT_TRUE(mumbles >= WHISPER_MUMBLES_MIN && mumbles <= WHISPER_MUMBLES_MAX);
  TEST_ASSERT_EQUAL_INT(0, r.count(ges(Gesture::Yap)));             // a whisper, not a yap
  TEST_ASSERT_FLOAT_WITHIN(0.001f, r.cfg.volume, r.rob.audio.volume);   // volume restored
  TEST_ASSERT_TRUE(took < 5 * kMin + 10 * kSec);
  checkBody(r, "whisper", false);
  // A touch catches it too.
  Rig& t = newRig();
  WhisperPrank& q = make<WhisperPrank>();
  t.start(q);
  TEST_ASSERT_TRUE(t.runUntil(snd(Sound::BlaBla), 30 * kSec));
  t.rob.world.raw.touch[0] = true;
  t.rob.publish();
  t.tick();
  TEST_ASSERT_EQUAL_INT(1, t.rob.trace.countAct(Act::AudioStop));
  TEST_ASSERT_EQUAL_INT((int)Expression::Innocent, (int)t.rob.face.cur);
}

static void test_whisper_needs_a_quiet_room(void) {
  Rig& r = newRig();
  WhisperPrank& p = make<WhisperPrank>();
  const auto score = [&]() { Ctx c = r.ctx(); return p.score(c); };
  TEST_ASSERT_TRUE(score() > 0);
  r.rob.world.raw.talking = true;
  r.rob.world.raw.micEnvelope = 350;
  r.rob.publish();
  TEST_ASSERT_EQUAL_FLOAT(0.f, score());
  // Mumbles wait while the owner is already close.
  Rig& n = newRig();
  n.rob.world.owner(true, 40);
  n.rob.publish();
  WhisperPrank& q = make<WhisperPrank>();
  n.start(q);
  n.runFor(40 * kSec);
  ASSERT_NEVER(n, snd(Sound::BlaBla));
}

static void test_whisper_abort_film_chaos(void) {
  abortSweep<WhisperPrank>(nullptr, {0, 20, 3000, 8000, 15000, 30000, 60000, 120000});
  // abort() puts the volume back whatever the step.
  Rig& r = newRig();
  WhisperPrank& p = make<WhisperPrank>();
  r.start(p);
  TEST_ASSERT_TRUE(r.runUntil(snd(Sound::BlaBla), 30 * kSec));
  r.abortNow();
  TEST_ASSERT_FLOAT_WITHIN(0.001f, r.cfg.volume, r.rob.audio.volume);
  TEST_ASSERT_TRUE(r.rob.trace.countAct(Act::AudioStop) >= 1);
  checkBody(r, "abort while mumbling", true);
  checkFilmFaster<WhisperPrank>(nullptr, 6 * kMin, 60 * kSec);
  chaos<WhisperPrank>(6 * kMin, 60 * kSec);
}

// ================================================================ judge

static void test_judge_turns_after_a_long_talk(void) {
  Rig& r = newRig();
  r.ownerHeading = 30;                         // the owner sits to the right
  JudgePrank& p = make<JudgePrank>();
  r.rob.world.talkBetween(2 * kSec, 40 * kSec);
  r.start(p);
  TEST_ASSERT_TRUE(r.runUntil(ges(Gesture::EarsBack), 60 * kSec));
  const uint32_t turnAt = r.times(expr(Expression::Suspicious))[0];
  TEST_ASSERT_TRUE(turnAt >= 2 * kSec + JUDGE_TALK_MS && turnAt <= 2 * kSec + JUDGE_TALK_MS + kSec);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 0.5f, r.rob.motion.headPos);   // head on the owner
  TEST_ASSERT_FALSE(r.rob.face.idle);
  const uint32_t took = r.runToEnd(60 * kSec);
  ASSERT_ORDER(r, expr(Expression::Suspicious), ges(Gesture::EarsBack), snd(Sound::Sigh),
               ges(Gesture::LookAway), expr(Expression::Bored), expr(Expression::Neutral));
  TEST_ASSERT_TRUE(took >= 2 * kSec + JUDGE_TALK_MS + 4 * kSec);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "judged", false);
}

static void test_judge_short_talk_is_forgiven(void) {
  // Twelve seconds of talk, then silence: no verdict, the prank ends by itself.
  Rig& r = newRig();
  const uint32_t took = playThrough<JudgePrank>(r, [](Rig& x) { x.rob.world.talkBetween(2 * kSec, 14 * kSec); },
                                                false, 7 * kMin);
  ASSERT_NEVER(r, expr(Expression::Suspicious));
  ASSERT_NEVER(r, snd(Sound::Sigh));
  TEST_ASSERT_TRUE(took >= 3 * kMin && took <= 6 * kMin + kSec);
  checkBody(r, "short talk", false);
  // Two spells with a pause longer than the reset: neither reaches 20 s.
  Rig& s = newRig();
  playThrough<JudgePrank>(s, [](Rig& x) {
    x.rob.world.talkBetween(2 * kSec, 14 * kSec);
    x.rob.world.talkBetween(20 * kSec, 32 * kSec);
  }, false, 7 * kMin);
  ASSERT_NEVER(s, expr(Expression::Suspicious));
  // A one-second breath inside the talk is forgiven: the count goes on.
  Rig& t = newRig();
  playThrough<JudgePrank>(t, [](Rig& x) {
    x.rob.world.talkBetween(2 * kSec, 14 * kSec);
    x.rob.world.talkBetween(15 * kSec, 40 * kSec);
  }, false, 7 * kMin);
  TEST_ASSERT_EQUAL_INT(1, t.count(expr(Expression::Suspicious)));
  // Quiet hours: the side-eye yes, the sigh no.
  Rig& q = newRig();
  q.quietHours = true;
  playThrough<JudgePrank>(q, [](Rig& x) { x.rob.world.talkBetween(2 * kSec, 40 * kSec); }, false, 7 * kMin);
  TEST_ASSERT_EQUAL_INT(1, q.count(expr(Expression::Suspicious)));
  ASSERT_NEVER(q, snd(Sound::Sigh));
}

static void test_judge_abort_film_chaos(void) {
  const Setup talk = [](Rig& x) { x.rob.world.talkBetween(2 * kSec, 40 * kSec); };
  abortSweep<JudgePrank>(talk, {0, 20, 5000, 21000, 22500, 24000, 27000, 31000, 33000});
  Rig& r = newRig();
  r.ownerHeading = 30;
  JudgePrank& p = make<JudgePrank>();
  talk(r);
  r.start(p);
  TEST_ASSERT_TRUE(r.runUntil(ges(Gesture::EarsBack), 60 * kSec));
  r.abortNow();
  TEST_ASSERT_TRUE(fabsf(r.rob.motion.headPos) < 0.01f);
  checkBody(r, "abort while judging", true);
  checkFilmFaster<JudgePrank>(talk, 60 * kSec, 20 * kSec);
  chaos<JudgePrank>(7 * kMin, 40 * kSec);
}

// ================================================================ gift (New Year pack)

namespace {
void packOn(Rig& x, int32_t toNewYear) {
  x.cfg.packNewYear = true;
  x.rob.comms.toNewYear = toNewYear;
}
}  // namespace

static void test_gift_counts_the_days_and_cancels_the_presents(void) {
  Rig& r = newRig();
  const uint32_t took = playThrough<GiftPrank>(r, [](Rig& x) { packOn(x, 5 * 86400 + 3600); }, false, 4 * kMin);
  TEST_ASSERT_EQUAL_STRING("до Нового года 5 дн.", r.rob.trace.textOf(0));
  TEST_ASSERT_EQUAL_STRING(strings::CAP_NO_GIFTS, r.rob.trace.textOf(1));
  ASSERT_ORDER(r, expr(Expression::Pleased), ges(Gesture::LookAtOwner), anyText(), expr(Expression::Neutral),
               snd(Sound::Jingle), expr(Expression::Evil), ges(Gesture::TailWag), expr(Expression::Neutral));
  const int bells = r.count(snd(Sound::Jingle));
  TEST_ASSERT_TRUE(bells >= 1 && bells <= 2);
  TEST_ASSERT_EQUAL_INT(bells, r.count(expr(Expression::Evil)));
  // The bells come after a random wait, never right after the countdown.
  TEST_ASSERT_TRUE(r.times(snd(Sound::Jingle))[0] >= GIFT_CAPTION_MS + 20 * kSec);
  TEST_ASSERT_TRUE(took <= 4 * kMin);
  TEST_ASSERT_TRUE(r.rob.face.idle);
  checkBody(r, "no presents", false);
}

static void test_gift_caption_follows_the_clock(void) {
  struct Case { int32_t left; const char* text; };
  const Case cases[] = {
      {2 * 3600 + 100, "до Нового года 2 ч."},
      {100, "до Нового года сегодня!"},
      {365 * 86400, "до Нового года 365 дн."},
  };
  for (const Case& c : cases) {
    Rig& r = newRig();
    GiftPrank& p = make<GiftPrank>();
    packOn(r, c.left);
    r.start(p);
    TEST_ASSERT_EQUAL_STRING(c.text, r.rob.trace.textOf(0));
    TEST_ASSERT_TRUE(strlen(r.rob.trace.textOf(0)) <= 47);
  }
  // No valid clock: no countdown caption, the bells and the grin still come.
  Rig& n = newRig();
  playThrough<GiftPrank>(n, [](Rig& x) { packOn(x, -1); }, true, 30 * kSec);
  TEST_ASSERT_EQUAL_STRING(strings::CAP_NO_GIFTS, n.rob.trace.textOf(0));
  TEST_ASSERT_TRUE(n.count(snd(Sound::Jingle)) >= 1);
}

static void test_gift_only_with_the_pack(void) {
  Rig& r = newRig();
  GiftPrank& p = make<GiftPrank>();
  const auto score = [&]() { Ctx c = r.ctx(); return p.score(c); };
  TEST_ASSERT_EQUAL_FLOAT(0.f, score());              // pack off (the default)
  packOn(r, 86400);
  TEST_ASSERT_TRUE(score() > 0);
  r.quietHours = true;                                // the bells are noise
  TEST_ASSERT_EQUAL_FLOAT(0.f, score());
}

static void test_gift_abort_film_chaos(void) {
  const Setup pack = [](Rig& x) { packOn(x, 10 * 86400); };
  abortSweep<GiftPrank>(pack, {0, 20, 2000, 5000, 20000, 40000, 90000, 150000});
  Rig& r = newRig();
  GiftPrank& p = make<GiftPrank>();
  pack(r);
  r.start(p);
  TEST_ASSERT_TRUE(r.runUntil(snd(Sound::Jingle), 3 * kMin));
  r.abortNow();
  TEST_ASSERT_EQUAL_STRING("", r.rob.face.lastText);
  TEST_ASSERT_TRUE(r.rob.trace.countAct(Act::AudioStop) >= 1);
  checkBody(r, "abort in the payoff", true);
  checkFilmFaster<GiftPrank>(pack, 4 * kMin, 30 * kSec);
  chaos<GiftPrank>(4 * kMin, 30 * kSec);
}

// ================================================================ through the brain

namespace {
struct Case {
  const char* name;
  std::function<void(BrainRig&)> setup;
  uint32_t limitMs;
  std::vector<Step> payoff;          // what the body must have done, in this order
};

const std::vector<Case>& cases() {
  static const std::vector<Case> all = {
#if HAS_WHEELS
      {"cat_mug", nullptr, 90 * kSec,
       {man(Maneuver::GoToEdge), man(Maneuver::FollowEdge), ges(Gesture::PawSwipe), snd(Sound::EvilLaugh)}},
#endif
      {"smoke_det", nullptr, 26 * kMin,
       {snd(Sound::SmokeDetector), snd(Sound::SmokeDetector), snd(Sound::SmokeDetector)}},
      {"near_rhythm", nullptr, 12 * kMin, {snd(Sound::Beep), snd(Sound::Beep), snd(Sound::Beep)}},
#if HAS_WHEELS
      {"phone_vib", nullptr, 15 * kSec, {expr(Expression::Innocent), man(Maneuver::Wiggle), man(Maneuver::Wiggle)}},
#else
      {"phone_vib", nullptr, 15 * kSec,
       {expr(Expression::Innocent), Step{Act::Tone, PHONE_VIB_BUZZ_HZ}, Step{Act::Tone, PHONE_VIB_BUZZ_HZ}}},
#endif
      {"play_dead", [](BrainRig& b) { b.rob.world.tofAt(10 * kSec, 120); }, 9 * kMin,
       {screen(false), screen(true), snd(Sound::Scream), ges(Gesture::Bite), snd(Sound::EvilLaugh)}},
#if HAS_WHEELS
      {"edge_peek", nullptr, 60 * kSec,
       {man(Maneuver::EdgePeek), expr(Expression::Suspicious), expr(Expression::Smug), man(Maneuver::Backward)}},
#endif
      {"stare", nullptr, 100 * kSec, {ges(Gesture::LookAtOwner), ges(Gesture::LookAway), snd(Sound::Sigh)}},
      {"dodge", [](BrainRig& b) {
         b.rob.world.tofRamp(5000, 5600, 400, 100);
         b.rob.world.tofAt(6500, TOF_NONE_MM);
       }, 6 * kMin, {expr(Expression::Mocking), snd(Sound::Raspberry),
#if HAS_WHEELS
                     man(Maneuver::Dodge)
#else
                     ges(Gesture::TailFlick)
#endif
       }},
      {"echo", [](BrainRig& b) { b.rob.world.clapAt(5000); b.rob.world.clapAt(5500); }, 6 * kMin,
       {expr(Expression::Mocking), snd(Sound::Beep), snd(Sound::Beep)}},
      {"mimic", [](BrainRig& b) { b.rob.world.talkBetween(3000, 9000); }, 6 * kMin,
       {expr(Expression::Mocking), ges(Gesture::Yap), snd(Sound::BlaBla), snd(Sound::BlaBla)}},
      {"fake_notif", nullptr, 11 * kMin,
       {snd(Sound::Notification), expr(Expression::Innocent), snd(Sound::Notification)}},
#if HAS_WHEELS
      {"sneak", [](BrainRig& b) { b.rob.world.owner(false); b.rob.publish(); }, 4 * kMin,
       {man(Maneuver::Wander), man(Maneuver::TurnToHeading), ges(Gesture::EarsUp), expr(Expression::Innocent)}},
#endif
      {"no_off", [](BrainRig& b) { b.rob.world.pressAt(1500); b.rob.world.pressAt(6000); }, 2 * kMin,
       {expr(Expression::Innocent), screen(false), snd(Sound::Hehe), screen(false), snd(Sound::Beep)}},
      {"clock", nullptr, 90 * kSec,
       {expr(Expression::Scheming), snd(Sound::Tick), snd(Sound::Tick), expr(Expression::Innocent)}},
      {"whisper", nullptr, 6 * kMin, {snd(Sound::BlaBla), snd(Sound::BlaBla), snd(Sound::BlaBla)}},
      {"judge", [](BrainRig& b) { b.rob.world.talkBetween(3000, 40000); }, 7 * kMin,
       {expr(Expression::Suspicious), ges(Gesture::EarsBack), snd(Sound::Sigh), ges(Gesture::LookAway)}},
      {"gift", [](BrainRig& b) { b.cfg.packNewYear = true; b.rob.comms.toNewYear = 10 * 86400; }, 4 * kMin,
       {anyText(), snd(Sound::Jingle), expr(Expression::Evil)}},
  };
  return all;
}

void checkBrainBody(BrainRig& b, const char* name, const char* what) {
  if (!b.rob.wheelsQuiet()) {
    b.rob.trace.dump(b.forcedAt);
    TEST_FAIL_MESSAGE(msg("%s (%s): the wheels are still driving", name, what));
  }
  if (!b.rob.pawRetracted()) {
    b.rob.trace.dump(b.forcedAt);
    TEST_FAIL_MESSAGE(msg("%s (%s): the paw was left out", name, what));
  }
  TEST_ASSERT_TRUE_MESSAGE(b.rob.face.screenOn, msg("%s (%s): the screen was left off", name, what));
}
}  // namespace

static void test_brain_runs_every_prank_to_the_end(void) {
  TEST_ASSERT_EQUAL_UINT32((uint32_t)kPrankCount, (uint32_t)cases().size());
  for (const Case& c : cases()) {
    BrainRig& b = newBrain();
    b.begin();
    b.advance(2 * kSec);
    if (c.setup) c.setup(b);
    TEST_ASSERT_TRUE_MESSAGE(b.force(c.name), msg("forcePrank(%s) was refused", c.name));
    TEST_ASSERT_EQUAL_INT((int)State::Prank, (int)b.brain.state());
    TEST_ASSERT_EQUAL_STRING(c.name, b.brain.currentPrankName());
    b.runPrankToEnd(c.limitMs);
    int from = 0, k = 0;
    for (const Step& s : c.payoff) {
      const int i = b.rob.trace.find(s, from);
      if (i < 0) {
        b.rob.trace.dump(b.forcedAt);
        TEST_FAIL_MESSAGE(msg("%s through the brain: payoff step %d (%s %d) is missing", c.name, k,
                              actName(s.act), s.value));
      }
      from = i + 1;
      ++k;
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE((int)State::Idle, (int)b.brain.state(),
                                  msg("%s: the brain is not idle after the prank", c.name));
    TEST_ASSERT_TRUE(b.rob.face.idle);
    b.advance(2500);
    checkBrainBody(b, c.name, "finished");

    const int start = b.logIndex(msg("[BRAIN] prank start %s forced=1", c.name));
    TEST_ASSERT_TRUE_MESSAGE(start >= 0, msg("%s: no 'prank start' line", c.name));
    const int end = b.logIndex(msg("[BRAIN] prank end %s aborted=0", c.name), start);
    if (end < 0) b.dumpLog();
    TEST_ASSERT_TRUE_MESSAGE(end > start, msg("%s: no 'prank end' line", c.name));
    TEST_ASSERT_TRUE(b.logIndex("[BRAIN] state prank -> idle", start) > start);
    TEST_ASSERT_TRUE(b.logIndex("[BRAIN] next prank in ", end) > end);
  }
}

static void test_brain_shake_aborts_every_prank(void) {
  const uint32_t points[] = {400, 3000, 7000, 12000};
  for (const Case& c : cases()) {
    for (uint32_t at : points) {
      BrainRig& b = newBrain();
      b.begin();
      b.advance(2 * kSec);
      if (c.setup) c.setup(b);
      TEST_ASSERT_TRUE(b.force(c.name));
      b.advance(at);
      const bool alive = b.prankRunning();
      b.post(Ev::Shake, 50);
      b.tick();
      TEST_ASSERT_FALSE_MESSAGE(b.prankRunning(), msg("%s: a shake did not stop the prank", c.name));
      if (alive) {
        TEST_ASSERT_TRUE_MESSAGE(b.logged(msg("[BRAIN] prank end %s aborted=1", c.name)),
                                 msg("%s: no 'aborted=1' line", c.name));
        TEST_ASSERT_EQUAL_INT((int)State::Reflex, (int)b.brain.state());
      }
      b.advance(2500);
      checkBrainBody(b, c.name, msg("shaken at %lu ms", (unsigned long)at));
      // Sulking follows the dizziness; then the robot is itself again: idle, or already busy
      // with the next scheduled prank (toxicity 3, no honeymoon), never still sulking.
      b.advance(100 * kSec);
      const State st = b.brain.state();
      TEST_ASSERT_TRUE_MESSAGE(st == State::Idle || st == State::Scheming || st == State::Prank,
                               msg("%s: still %s 100 s after the shake", c.name, stateName(st)));
      if (st == State::Idle) {
        TEST_ASSERT_TRUE(b.rob.face.idle);
        TEST_ASSERT_TRUE(b.rob.face.screenOn);   // (a running play_dead would have it off)
      }
    }
  }
}

static void test_brain_stop_command_restores_the_idle_robot(void) {
  const uint32_t points[] = {20, 1000, 4000, 9000};
  for (const Case& c : cases()) {
    for (uint32_t at : points) {
      BrainRig& b = newBrain();
      b.begin();
      b.advance(2 * kSec);
      if (c.setup) c.setup(b);
      TEST_ASSERT_TRUE(b.force(c.name));
      b.advance(at);
      b.cmd(CmdId::StopPrank);
      TEST_ASSERT_FALSE(b.prankRunning());
      TEST_ASSERT_EQUAL_INT((int)State::Idle, (int)b.brain.state());
      TEST_ASSERT_TRUE_MESSAGE(b.rob.face.idle, msg("%s: the idle face did not come back", c.name));
      TEST_ASSERT_TRUE(b.rob.face.screenOn);
      b.tick();
      TEST_ASSERT_FALSE(b.rob.motion.motorsBusy());
      b.advance(2500);
      checkBrainBody(b, c.name, msg("stopped at %lu ms", (unsigned long)at));
    }
  }
}

#if HAS_WHEELS
static void test_brain_lift_stops_a_driving_prank(void) {
  BrainRig& b = newBrain();
  b.begin();
  b.advance(2 * kSec);
  TEST_ASSERT_TRUE(b.force("cat_mug"));
  b.advance(6 * kSec);
  TEST_ASSERT_TRUE(b.rob.motion.motorsBusy());
  b.rob.world.raw.lifted = true;
  b.tick();
  TEST_ASSERT_EQUAL_INT((int)State::Held, (int)b.brain.state());
  TEST_ASSERT_FALSE(b.prankRunning());
  TEST_ASSERT_TRUE(b.logged("[BRAIN] prank end cat_mug aborted=1"));
  // Only the protest wiggle may run in the air.
  b.advance(200);
  if (b.rob.motion.motorsBusy()) {
    TEST_ASSERT_EQUAL_INT((int)Maneuver::Wiggle, (int)b.rob.motion.m);
  }
  b.rob.world.raw.lifted = false;
  b.advance(3 * kSec);
  TEST_ASSERT_EQUAL_INT((int)State::Offended, (int)b.brain.state());
  TEST_ASSERT_FALSE(b.rob.motion.motorsBusy());
  TEST_ASSERT_TRUE(b.rob.pawRetracted());
}
#else
static void test_brain_lift_stops_a_prank_without_wheels(void) {
  // Lite: a lift aborts the prank just the same, and nothing tries to spin in the air.
  BrainRig& b = newBrain();
  b.begin();
  b.advance(2 * kSec);
  TEST_ASSERT_TRUE(b.force("stare"));
  b.advance(3 * kSec);
  b.rob.world.raw.lifted = true;
  b.tick();
  TEST_ASSERT_EQUAL_INT((int)State::Held, (int)b.brain.state());
  TEST_ASSERT_FALSE(b.prankRunning());
  TEST_ASSERT_TRUE(b.logged("[BRAIN] prank end stare aborted=1"));
  b.advance(500);
  TEST_ASSERT_EQUAL_INT(0, b.rob.trace.countAct(Act::ManeuverStart));
  b.rob.world.raw.lifted = false;
  b.advance(3 * kSec);
  TEST_ASSERT_EQUAL_INT((int)State::Offended, (int)b.brain.state());
}
#endif

static void test_brain_fake_button_runs_no_off(void) {
  BrainRig& b = newBrain();
  b.begin();
  b.advance(2 * kSec);
  b.rob.world.t0 = b.rob.now;
  b.forcedAt = b.rob.now;
  b.rob.trace.clear();
  b.rob.world.pressAt(0, 200);         // the press the sensor task reports as FakeButton
  b.rob.world.pressAt(1500);
  b.rob.world.pressAt(6000);
  b.tick();
  b.post(Ev::FakeButton);
  TEST_ASSERT_EQUAL_STRING("no_off", b.brain.currentPrankName());
  TEST_ASSERT_TRUE(b.logged("[EV] t="));
  TEST_ASSERT_TRUE(b.logged(" FakeButton arg=0"));
  TEST_ASSERT_TRUE(b.logged("[BRAIN] prank start no_off forced=1"));
  b.runPrankToEnd(2 * kMin);
  int bad = -1;
  if (!b.rob.trace.inOrder({expr(Expression::Innocent), screen(false), screen(true), snd(Sound::Hehe),
                            screen(false), screen(true), snd(Sound::Beep)}, &bad)) {
    b.rob.trace.dump(b.forcedAt);
    TEST_FAIL_MESSAGE(msg("no_off through the brain: step %d missing", bad));
  }
  TEST_ASSERT_EQUAL_INT((int)State::Idle, (int)b.brain.state());
}

static void test_brain_schedules_real_pranks_by_itself(void) {
  BrainRig& b = newBrain();
  b.cfg.filmMode = true;               // no cooldowns, short waits
  b.begin();
  int started = 0;
  uint32_t longest = 0, since = 0;
  bool running = false;
  const uint32_t until = b.rob.now + 60 * kMin;
  while ((int32_t)(until - b.rob.now) > 0) {
    b.tick();
    const bool now = b.brain.state() == State::Prank;
    if (now && !running) {
      ++started;
      since = b.rob.now;
    }
    if (now) {
      const uint32_t d = b.rob.now - since;
      if (d > longest) longest = d;
      TEST_ASSERT_TRUE_MESSAGE(d < 5 * kMin, msg("%s runs for ever in film mode",
                                                 b.brain.currentPrankName()));
    }
    running = now;
  }
  TEST_ASSERT_TRUE_MESSAGE(started >= 10, "the brain started too few pranks in an hour of film mode");
  TEST_ASSERT_TRUE(b.logged("[MOOD] bored="));
}

// ================================================================ runner

static int runAll(void) {
  UNITY_BEGIN();
  RUN_TEST(test_registry_has_valid_pranks);
#if HAS_WHEELS
  RUN_TEST(test_cat_mug_pushes_the_mug);
  RUN_TEST(test_cat_mug_object_does_not_move);
  RUN_TEST(test_cat_mug_nothing_to_push);
  RUN_TEST(test_cat_mug_maneuver_failures);
  RUN_TEST(test_cat_mug_abort);
  RUN_TEST(test_cat_mug_film_and_chaos);
#endif
  RUN_TEST(test_smoke_det_chirps_with_a_straight_face);
  RUN_TEST(test_smoke_det_shuts_up_while_the_owner_looks_for_it);
  RUN_TEST(test_smoke_det_owner_who_stays_close_is_the_new_baseline);
  RUN_TEST(test_smoke_det_mug_in_front_of_the_tof);
  RUN_TEST(test_smoke_det_abort_film_chaos);
  RUN_TEST(test_near_rhythm_ten_beeps_a_gap_and_one_more);
  RUN_TEST(test_near_rhythm_abort_film_chaos);
  RUN_TEST(test_phone_vib_buzzes_innocently);
#if HAS_WHEELS
  RUN_TEST(test_phone_vib_without_wheels);
#else
  RUN_TEST(test_phone_vib_lite_shivers_the_head);
#endif
  RUN_TEST(test_phone_vib_abort_film_chaos);
  RUN_TEST(test_play_dead_scares_the_one_who_leans_in);
  RUN_TEST(test_play_dead_touch_and_settle_time);
  RUN_TEST(test_play_dead_nobody_comes);
  RUN_TEST(test_play_dead_abort_film_chaos);
#if HAS_WHEELS
  RUN_TEST(test_edge_peek_stares_from_the_edge);
  RUN_TEST(test_edge_peek_failures);
  RUN_TEST(test_edge_peek_abort_film_chaos);
#endif
  RUN_TEST(test_stare_does_not_blink);
  RUN_TEST(test_stare_is_silent_in_quiet_hours);
  RUN_TEST(test_stare_abort_film_chaos);
  RUN_TEST(test_dodge_jumps_back_from_the_hand);
  RUN_TEST(test_dodge_at_most_five_times);
  RUN_TEST(test_dodge_no_hand_and_no_wheels);
  RUN_TEST(test_dodge_abort_film_chaos);
  RUN_TEST(test_echo_answers_three_claps_with_three_beeps);
  RUN_TEST(test_echo_mocks_shouting);
  RUN_TEST(test_echo_silence);
  RUN_TEST(test_echo_abort_film_chaos);
  RUN_TEST(test_mimic_yaps_while_the_owner_talks);
  RUN_TEST(test_mimic_does_not_yap_along_for_ever);
  RUN_TEST(test_mimic_silence);
  RUN_TEST(test_mimic_abort_film_chaos);
  RUN_TEST(test_fake_notif_dings_in_a_quiet_room);
  RUN_TEST(test_fake_notif_waits_for_the_right_moment);
  RUN_TEST(test_fake_notif_abort_film_chaos);
#if HAS_WHEELS
  RUN_TEST(test_sneak_moves_while_nobody_watches);
  RUN_TEST(test_sneak_owner_comes_back);
  RUN_TEST(test_sneak_maneuver_failures);
  RUN_TEST(test_sneak_abort_film_chaos);
#endif
  RUN_TEST(test_no_off_three_presses);
  RUN_TEST(test_no_off_owner_gives_up);
  RUN_TEST(test_no_off_impatient_owner);
  RUN_TEST(test_no_off_abort_film_chaos);
  RUN_TEST(test_clock_counts_down_and_nothing_happens);
  RUN_TEST(test_clock_needs_the_owner_in_view);
  RUN_TEST(test_clock_abort_film_chaos);
  RUN_TEST(test_whisper_mumbles_and_hushes_when_caught);
  RUN_TEST(test_whisper_needs_a_quiet_room);
  RUN_TEST(test_whisper_abort_film_chaos);
  RUN_TEST(test_judge_turns_after_a_long_talk);
  RUN_TEST(test_judge_short_talk_is_forgiven);
  RUN_TEST(test_judge_abort_film_chaos);
  RUN_TEST(test_gift_counts_the_days_and_cancels_the_presents);
  RUN_TEST(test_gift_caption_follows_the_clock);
  RUN_TEST(test_gift_only_with_the_pack);
  RUN_TEST(test_gift_abort_film_chaos);
  RUN_TEST(test_brain_runs_every_prank_to_the_end);
  RUN_TEST(test_brain_shake_aborts_every_prank);
  RUN_TEST(test_brain_stop_command_restores_the_idle_robot);
#if HAS_WHEELS
  RUN_TEST(test_brain_lift_stops_a_driving_prank);
#else
  RUN_TEST(test_brain_lift_stops_a_prank_without_wheels);
#endif
  RUN_TEST(test_brain_fake_button_runs_no_off);
  RUN_TEST(test_brain_schedules_real_pranks_by_itself);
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
