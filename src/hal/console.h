#pragma once
// Troll Bot — the serial console on the native USB port (115200, any line ending).
//
// One command per line. Every answer is one or more lines that start with a fixed tag, and
// every command ends with "[CON] ok <command>" or "[CON] err <command> reason=<why>":
//
//   help | status | mood | pranks | sensors | sensors watch <ms> | sensors stop
//   events on|off | brain on|off | film on|off
//   prank <name> | stop
//   say <sound> | face <expression> | gesture <name or number> | man <name or number> [param]
//   drive <l> <r> <ms> | servo <ch> <deg>
//   selftest | selftest <module> [<module> ...] | selftest motors [force]
//   cal cliff | cal touch | heading reset | reboot
//
// The console task (core 0, low priority) is also the only writer of the tagged log lines:
// it moves the Diag ring to the port. It never calls the brain: everything that concerns the
// brain is posted to the CommandBus, exactly like the web panel does.
#include <Arduino.h>
#include "config.h"
#include "core/types.h"

namespace troll {

class SensorHub;
class MotionController;
class Servos;
class AudioEngine;
class WifiManager;
class SelfTest;

struct ConsoleDeps {
  Settings*         cfg = nullptr;
  SensorHub*        sensors = nullptr;
  MotionController* motion = nullptr;
  Servos*           servos = nullptr;
  AudioEngine*      audio = nullptr;
  WifiManager*      wifi = nullptr;
  SelfTest*         selftest = nullptr;
  bool (*updating)() = nullptr;        // a firmware update is being written
  bool (*saveSettings)(const Settings&) = nullptr;
};

class Console {
 public:
  void begin(const ConsoleDeps& deps);
  void startTask();
  // Writes everything that waits in the Diag ring to the port. For setup(), before the task
  // runs, and for the task itself.
  void flushLog();

 private:
  static constexpr uint8_t kMaxArgs = 8;

  static void taskEntry(void* self);
  void loop();
  void readInput();
  void exec(char* line);
  void watchNet();

  void ok(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
  void err(const char* what, const char* reason);
  bool post(CmdId id, int32_t arg = 0, const char* text = nullptr);
  bool readTelemetry();

  void cmdHelp();
  void cmdStatus();
  void cmdMood();
  void cmdPranks();
  void cmdSensors(uint8_t argc, char** argv);
  void cmdSwitch(uint8_t argc, char** argv);
  void cmdPrank(uint8_t argc, char** argv);
  void cmdSay(uint8_t argc, char** argv);
  void cmdFace(uint8_t argc, char** argv);
  void cmdGesture(uint8_t argc, char** argv);
  void cmdManeuver(uint8_t argc, char** argv);
  void cmdDrive(uint8_t argc, char** argv);
  void cmdServo(uint8_t argc, char** argv);
  void cmdSelfTest(uint8_t argc, char** argv);
  void cmdCal(uint8_t argc, char** argv);
  void cmdReboot();
  void printSensors();

  ConsoleDeps d_;
  Telemetry*  tm_ = nullptr;
  char        line_[CONSOLE_LINE_MAX + 1] = {0};
  size_t      len_ = 0;
  bool        overflow_ = false;
  bool        lastWasCr_ = false;
  uint32_t    watchMs_ = 0, watchAt_ = 0;
  bool        driveOn_ = false;
  uint32_t    driveStopAt_ = 0;
  bool        netSeen_ = false, prevUp_ = false, prevAp_ = false;
  uint32_t    droppedSeen_ = 0;
  TaskHandle_t task_ = nullptr;
};

}  // namespace troll
