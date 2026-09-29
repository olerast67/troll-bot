#pragma once
// Troll Bot — self-test: checks the body module by module and reports one line per module,
//
//   [SELFTEST] <module> PASS|FAIL|SKIP|CHECK <key=value ...> ; <hint>
//
// PASS / FAIL  the firmware can judge by itself
// CHECK        a person has to look, listen or touch (the hint says what)
// SKIP         the module is absent or the test does not apply
// plus "[SELFTEST] <module> WAIT ..." while the test waits for a touch or a clap, and
// "[SELFTEST] SUMMARY pass=.. fail=.. skip=.. check=.." at the end.
//
// The test runs in its own low-priority task on core 0 and may block there. The brain is
// paused for the whole run (CmdId::Pause through the CommandBus) and resumed afterwards, so no
// prank and no reflex fights the test. The wheels are only tested on request, and only while
// the robot is lifted unless the request says "force".
//
// The same results are kept for the web panel (GET /api/selftest, /api/selftest/result).
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "config.h"
#include "core/types.h"

namespace troll {

class SensorHub;
class MotionController;
class Servos;
class Face;
class AudioEngine;
class WifiManager;

enum class StModule : uint8_t {
  Board = 0, Fs, Power, I2c, Imu, Tof, Cliff, Touch, Mic, Radar,
  Display, Buzzer, Speaker, Servos, Motors, Wifi,
  _Count
};

enum class StVerdict : uint8_t { None = 0, Pass, Fail, Skip, Check };

struct StResult {
  StVerdict   verdict = StVerdict::None;
  char        detail[224] = {0};   // "key=value key=value"
  const char* hint = "";           // English, for the serial log
  const char* hintRu = "";         // Russian, for the panel
};

struct StReport {
  bool        running = false;
  uint32_t    runId = 0;            // 0 = no run since boot
  uint32_t    mask = 0;             // modules of this run, bit = (1 << StModule)
  int8_t      current = -1;         // module being tested, -1 = none
  const char* prompt = "";          // what the person should do right now ("" = nothing)
  const char* promptRu = "";
  const char* aborted = "";         // why the run did not happen ("" = it did)
  uint8_t     pass = 0, fail = 0, skip = 0, check = 0;
  StResult    results[(uint8_t)StModule::_Count];
};

struct SelfTestDeps {
  Settings*         cfg = nullptr;
  SensorHub*        sensors = nullptr;
  MotionController* motion = nullptr;
  Servos*           servos = nullptr;
  Face*             face = nullptr;
  AudioEngine*      audio = nullptr;
  WifiManager*      wifi = nullptr;
  bool              fsMounted = false;
  bool (*updating)() = nullptr;        // "a firmware update is being written": no test then
};

class SelfTest {
 public:
  enum class Start : uint8_t { Ok = 0, Busy, Updating, NotReady };

  static constexpr uint32_t kEverything = (1u << (uint8_t)StModule::_Count) - 1u;
  static constexpr uint32_t kMotors     = 1u << (uint8_t)StModule::Motors;
  static constexpr uint32_t kDefault    = kEverything & ~kMotors;   // `selftest` without arguments

  void begin(const SelfTestDeps& deps);
  // Starts a run in the self-test task and returns at once. Any task.
  Start start(uint32_t mask, bool forceMotors);
  bool  running() const { return running_; }
  // Copy of the results so far. Any task; waits a few milliseconds at most.
  bool  report(StReport& out);

  static const char* moduleName(StModule m);
  static int         moduleFromName(const char* n);      // -1 = unknown
  static const char* verdictName(StVerdict v);
  static const char* startName(Start s);
  static const char* resetReason();                      // why the chip booted: "power_on", "panic", ...

 private:
  static void taskEntry(void* self);
  void run();
  bool pauseBrain(bool& wasPaused);
  void resumeBrain();
  void waitQuiet(uint32_t maxMs);
  void setPrompt(StModule m, const char* en, const char* ru);
  void result(StModule m, StVerdict v, const char* hint, const char* hintRu, const char* fmt, ...)
      __attribute__((format(printf, 6, 7)));

  void testBoard();
  void testFs();
  void testPower();
  void testI2c();
  void testImu();
  void testTof();
  void testCliff();
  void testTouch();
  void testMic();
  void testRadar();
  void testDisplay();
  void testBuzzer();
  void testSpeaker();
  void testServos();
  void testMotors();
  void testWifi();

  SelfTestDeps      d_;
  SemaphoreHandle_t mtx_ = nullptr;
  Telemetry*        tm_ = nullptr;        // scratch for telemetryShare.read(), self-test task only
  StReport          rep_;                 // guarded by mtx_
  volatile bool     running_ = false;
  uint32_t          mask_ = 0;
  bool              force_ = false;
  uint32_t          runs_ = 0;
};

}  // namespace troll
