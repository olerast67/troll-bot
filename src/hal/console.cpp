// Troll Bot — serial console, see console.h.
//
// Threading: everything here runs in the console task. Commands for the brain go through the
// CommandBus; the body is reached through the thread-safe entry points of MotionController /
// AudioEngine / SensorHub. Blocking work (sensor calibration) blocks this task only.
#include "console.h"
#include <WiFi.h>
#include <stdarg.h>
#include <stdlib.h>
#include <strings.h>
#include "diag.h"
#include "event_bus.h"
#include "sensors.h"
#include "motion.h"
#include "servos.h"
#include "audio.h"
#include "selftest.h"
#include "web/wifi_mgr.h"

#ifndef TROLL_FW_VERSION
#define TROLL_FW_VERSION "dev"
#endif

namespace troll {

namespace {
constexpr uint32_t kRadarReportMs = RADAR_TIMEOUT_MS + 1500;   // the radar verdict is in by then
constexpr uint32_t kLineWaitMs   = 200;
constexpr size_t   kChunk        = 256;
constexpr size_t   kFlushMax     = 4096;     // bytes written to the port per console tick
constexpr uint32_t kRebootDelay  = 300;
constexpr uint32_t kDriveMinMs   = 20;

inline bool isOn(const char* s) { return strcasecmp(s, "on") == 0 || strcmp(s, "1") == 0; }
inline bool isOff(const char* s) { return strcasecmp(s, "off") == 0 || strcmp(s, "0") == 0; }

// "12", "-3": a whole number and nothing else.
bool parseInt(const char* s, long& out) {
  if (s == nullptr || *s == 0) return false;
  char* end = nullptr;
  const long v = strtol(s, &end, 10);
  if (end == s || *end != 0) return false;
  out = v;
  return true;
}

bool parseFloat(const char* s, float& out) {
  if (s == nullptr || *s == 0) return false;
  char* end = nullptr;
  const float v = strtof(s, &end);
  if (end == s || *end != 0 || !__builtin_isfinite(v)) return false;
  out = v;
  return true;
}
}  // namespace

// ================================================================ lifecycle

void Console::begin(const ConsoleDeps& deps) {
  d_ = deps;
  if (tm_ == nullptr) tm_ = new Telemetry();
  len_ = 0;
  overflow_ = false;
}

void Console::startTask() {
  if (task_ != nullptr) return;
  if (xTaskCreatePinnedToCore(taskEntry, "console", TASK_CONSOLE_STACK, this, TASK_PRIO_CONSOLE, &task_,
                              CORE_NETWORK) != pdPASS) {
    task_ = nullptr;
    log_e("console: task creation failed");
  }
}

void Console::taskEntry(void* self) { static_cast<Console*>(self)->loop(); }

void Console::loop() {
  const uint32_t startedAt = millis();
  bool radarReported = false;
  for (;;) {
    const uint32_t now = millis();
    readInput();
    if (!radarReported && now - startedAt >= kRadarReportMs && d_.sensors != nullptr) {
      radarReported = true;              // the boot report came too early to know
      diag.printf("[BOOT] radar=%d frames=%lu", d_.sensors->radarOk() ? 1 : 0,
                  (unsigned long)d_.sensors->radarFrames());
    }
    if (driveOn_ && (int32_t)(now - driveStopAt_) >= 0) {
      driveOn_ = false;
      if (d_.motion) d_.motion->stop();
    }
    if (watchMs_ != 0 && (int32_t)(now - watchAt_) >= 0) {
      watchAt_ = now + watchMs_;
      printSensors();
    }
    watchNet();
    const uint32_t dropped = diag.dropped();
    if (dropped != droppedSeen_) {
      diag.printf("[CON] log overflow, %lu line(s) lost so far", (unsigned long)dropped);
      droppedSeen_ = diag.dropped();
    }
    flushLog();
    vTaskDelay(pdMS_TO_TICKS(CONSOLE_PERIOD_MS));
  }
}

void Console::flushLog() {
  char chunk[kChunk];
  size_t total = 0;
  while (total < kFlushMax) {
    const size_t n = diag.drain(chunk, sizeof(chunk));
    if (n == 0) break;
    Serial.write(reinterpret_cast<const uint8_t*>(chunk), n);
    total += n;
  }
}

// ================================================================ input

void Console::readInput() {
  int budget = 256;
  while (budget-- > 0 && Serial.available() > 0) {
    const int c = Serial.read();
    if (c < 0) break;
    if (c == '\r' || c == '\n') {
      if (c == '\n' && lastWasCr_) {       // CR LF counts once
        lastWasCr_ = false;
        continue;
      }
      lastWasCr_ = c == '\r';
      if (overflow_) {
        err("line", "too_long");
      } else if (len_ > 0) {
        line_[len_] = 0;
        exec(line_);
      }
      len_ = 0;
      overflow_ = false;
      continue;
    }
    lastWasCr_ = false;
    if (c == 8 || c == 127) {              // backspace
      if (len_ > 0) len_--;
      continue;
    }
    if (c < 32) continue;
    if (len_ < CONSOLE_LINE_MAX) line_[len_++] = (char)c;
    else overflow_ = true;
  }
}

void Console::exec(char* line) {
  char* argv[kMaxArgs];
  uint8_t argc = 0;
  char* save = nullptr;
  for (char* tok = strtok_r(line, " \t", &save); tok != nullptr && argc < kMaxArgs;
       tok = strtok_r(nullptr, " \t", &save)) {
    argv[argc++] = tok;
  }
  if (argc == 0) return;
  const char* c = argv[0];

  if (strcasecmp(c, "help") == 0 || strcmp(c, "?") == 0) cmdHelp();
  else if (strcasecmp(c, "status") == 0) cmdStatus();
  else if (strcasecmp(c, "mood") == 0) cmdMood();
  else if (strcasecmp(c, "pranks") == 0) cmdPranks();
  else if (strcasecmp(c, "sensors") == 0) cmdSensors(argc, argv);
  else if (strcasecmp(c, "events") == 0 || strcasecmp(c, "brain") == 0 || strcasecmp(c, "film") == 0) {
    cmdSwitch(argc, argv);
  }
  else if (strcasecmp(c, "prank") == 0) cmdPrank(argc, argv);
  else if (strcasecmp(c, "stop") == 0) {
    driveOn_ = false;
    if (d_.motion) d_.motion->stop();
    if (post(CmdId::StopPrank)) ok("stop");
    else err("stop", "brain_busy");
  }
  else if (strcasecmp(c, "say") == 0) cmdSay(argc, argv);
  else if (strcasecmp(c, "face") == 0) cmdFace(argc, argv);
  else if (strcasecmp(c, "gesture") == 0) cmdGesture(argc, argv);
  else if (strcasecmp(c, "man") == 0) cmdManeuver(argc, argv);
  else if (strcasecmp(c, "drive") == 0) cmdDrive(argc, argv);
  else if (strcasecmp(c, "servo") == 0) cmdServo(argc, argv);
  else if (strcasecmp(c, "selftest") == 0) cmdSelfTest(argc, argv);
  else if (strcasecmp(c, "cal") == 0) cmdCal(argc, argv);
  else if (strcasecmp(c, "heading") == 0) {
    if (argc >= 2 && strcasecmp(argv[1], "reset") == 0 && d_.sensors) {
      d_.sensors->resetHeading();
      ok("heading reset");
    } else {
      err("heading", "usage:_heading_reset");
    }
  }
  else if (strcasecmp(c, "reboot") == 0) cmdReboot();
  else err(c, "unknown_command,_type_help");
}

// ================================================================ answers

void Console::ok(const char* fmt, ...) {
  char what[96];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(what, sizeof(what), fmt, ap);
  va_end(ap);
  diag.printfLong(kLineWaitMs, "[CON] ok %s", what);
}

void Console::err(const char* what, const char* reason) {
  diag.printfLong(kLineWaitMs, "[CON] err %.40s reason=%s", what, reason);
}

bool Console::post(CmdId id, int32_t arg, const char* text) {
  Command c;
  c.id = id;
  c.arg = arg;
  if (text != nullptr) {
    strncpy(c.text, text, sizeof(c.text) - 1);
    c.text[sizeof(c.text) - 1] = 0;
  }
  return commands.post(c);
}

bool Console::readTelemetry() {
  if (tm_ == nullptr) return false;
  telemetryShare.read(*tm_);
  return true;
}

// ================================================================ commands

void Console::cmdHelp() {
  static const char* const kHelp[] = {
      "help ; this list",
      "status ; state, current prank, flags, memory, network: one [STATUS] line",
      "mood ; the four mood dials: one [MOOD] line",
      "pranks ; every prank with its learned weight: [PRANK] lines",
      "sensors ; one [SENS] line with every field of the sensor snapshot",
      "sensors watch <ms> ; a [SENS] line every <ms> (100 or more) until `sensors stop`",
      "sensors stop ; ends `sensors watch`",
      "events on|off ; [EV] line for every event the brain receives (off after boot)",
      "brain on|off ; off = paused: no pranks, no reflexes, the body answers only to commands",
      "film on|off ; film mode: no cooldowns, no honeymoon, no quiet hours, short waits",
      "prank <name> ; starts a prank now, names from `pranks`",
      "stop ; stops the prank and the wheels",
      "say <sound> ; plays a sound: beep, scream, hehe, notification, ... or its number",
      "face <expression> ; neutral, evil, innocent, dizzy, dead, ... or its number",
      "gesture <name or number> ; look_at_owner, paw_swipe, tail_wag, yap, relax, ...",
      "man <name or number> [param] ; forward 10, turn -90, go_to_edge, wiggle 500, stop, ...",
      "drive <l> <r> <ms> ; wheels at -1..1 each for <ms> (at most 2000), cliff guard stays on",
      "servo <ch> <deg> ; channel 0..5 (head paw jaw ear_l ear_r tail) to 0..180 degrees",
      "selftest ; every module except the motors, [SELFTEST] lines, ends with SUMMARY",
      "selftest <module> [<module> ...] ; board fs power i2c imu tof cliff touch mic radar display buzzer speaker servos wifi",
      "selftest motors ; wheel test, only while the robot is lifted",
      "selftest motors force ; wheel test on the desk, the robot moves a few centimetres",
      "cal cliff ; calibrates the edge sensors, robot on the desk with all three sensors over it",
      "cal touch ; calibrates the touch pads, hands off",
      "heading reset ; the owner is where the robot faces now",
      "reboot ; restarts the firmware",
  };
  for (const char* h : kHelp) diag.printfLong(kLineWaitMs, "[HELP] %s", h);
  ok("help");
}

void Console::cmdStatus() {
  if (!readTelemetry() || d_.cfg == nullptr || d_.sensors == nullptr) {
    err("status", "not_ready");
    return;
  }
  const Telemetry& t = *tm_;
  const SensorSnapshot s = d_.sensors->snapshot();
  const bool up = d_.wifi != nullptr && d_.wifi->connected();
  const bool ap = d_.wifi != nullptr && d_.wifi->apMode();
  const String ip = d_.wifi != nullptr ? d_.wifi->ip() : String("");
  diag.printfLong(kLineWaitMs,
                  "[STATUS] variant=%s state=%s prank=%s paused=%d film=%d toxicity=%u owner=%d quiet=%d honeymoon=%d "
                  "next_prank_s=%lu uptime_s=%lu selftest=%d events=%d watch_ms=%lu wheels=%d sound=%d "
                  "vbat=%.2f batt_pct=%u charging=%d wifi=%d ap=%d ip=%s rssi=%d time_valid=%d "
                  "heap_free=%lu heap_min=%lu psram_free=%lu fw=%s",
                  TROLL_VARIANT_NAME, stateName(t.state), t.currentPrank[0] ? t.currentPrank : "-", t.paused ? 1 : 0,
                  d_.cfg->filmMode ? 1 : 0, (unsigned)d_.cfg->toxicity, t.ownerHere ? 1 : 0,
                  t.quietHours ? 1 : 0, t.honeymoon ? 1 : 0, (unsigned long)(t.nextPrankInMs / 1000u),
                  (unsigned long)(t.uptimeMs / 1000u),
                  (d_.selftest != nullptr && d_.selftest->running()) ? 1 : 0, diag.events() ? 1 : 0,
                  (unsigned long)watchMs_, d_.cfg->wheelsEnabled ? 1 : 0, d_.cfg->soundEnabled ? 1 : 0,
                  (double)s.vbat, (unsigned)s.battPct, s.charging ? 1 : 0, up ? 1 : 0, ap ? 1 : 0,
                  ip.length() ? ip.c_str() : "-", up ? (int)WiFi.RSSI() : 0,
                  (d_.wifi != nullptr && d_.wifi->timeValid()) ? 1 : 0, (unsigned long)ESP.getFreeHeap(),
                  (unsigned long)ESP.getMinFreeHeap(), (unsigned long)ESP.getFreePsram(),
                  TROLL_FW_VERSION);
  ok("status");
}

void Console::cmdMood() {
  if (!readTelemetry()) {
    err("mood", "not_ready");
    return;
  }
  const Mood& m = tm_->mood;
  diag.printfLong(kLineWaitMs, "[MOOD] bored=%.1f grudge=%.1f bold=%.1f fatigue=%.1f", (double)m.boredom,
                  (double)m.grudge, (double)m.boldness, (double)m.fatigue);
  ok("mood");
}

void Console::cmdPranks() {
  if (!readTelemetry()) {
    err("pranks", "not_ready");
    return;
  }
  const uint8_t n = tm_->prankCount < MAX_PRANKS ? tm_->prankCount : MAX_PRANKS;
  for (uint8_t i = 0; i < n; i++) {
    const PrankStat& p = tm_->pranks[i];
    diag.printfLong(kLineWaitMs,
                    "[PRANK] name=%s learned=%.2f runs=%u reactions=%u available=%d wheels=%d running=%d",
                    p.name, (double)p.learned, (unsigned)p.runs, (unsigned)p.reactions,
                    p.available ? 1 : 0, p.wheels ? 1 : 0,
                    strcmp(p.name, tm_->currentPrank) == 0 ? 1 : 0);
  }
  ok("pranks count=%u", (unsigned)n);
}

void Console::printSensors() {
  if (d_.sensors == nullptr) return;
  const SensorSnapshot s = d_.sensors->snapshot();
  diag.printfLong(kLineWaitMs,
                  "[SENS] t=%lu ax=%.2f ay=%.2f az=%.2f gx=%.1f gy=%.1f gz=%.1f heading=%.1f pitch=%.1f "
                  "roll=%.1f still=%d freefall=%d flipped=%d lifted=%d shaking=%d tof=%u object=%d "
                  "cliff=%d,%d,%d cliff_raw=%u,%u,%u touch=%d,%d,%d touch_since=%lu,%lu,%lu "
                  "touch_raw=%lu,%lu,%lu mic_env=%u mic_peak=%u talking=%d radar=%d owner=%d moving=%d "
                  "dist_cm=%u energy=%u vbat=%.2f batt_pct=%u charging=%d button=%d motors=%d",
                  (unsigned long)s.t, (double)s.ax, (double)s.ay, (double)s.az, (double)s.gx, (double)s.gy,
                  (double)s.gz, (double)s.heading, (double)s.pitch, (double)s.roll, s.still ? 1 : 0,
                  s.freeFall ? 1 : 0, s.flipped ? 1 : 0, s.lifted ? 1 : 0, s.shaking ? 1 : 0,
                  (unsigned)s.tofMm, s.objectAhead ? 1 : 0, s.cliff[0] ? 1 : 0, s.cliff[1] ? 1 : 0,
                  s.cliff[2] ? 1 : 0, (unsigned)s.cliffRaw[0], (unsigned)s.cliffRaw[1],
                  (unsigned)s.cliffRaw[2], s.touch[0] ? 1 : 0, s.touch[1] ? 1 : 0, s.touch[2] ? 1 : 0,
                  (unsigned long)s.touchSince[0], (unsigned long)s.touchSince[1],
                  (unsigned long)s.touchSince[2], (unsigned long)s.touchRaw[0],
                  (unsigned long)s.touchRaw[1], (unsigned long)s.touchRaw[2], (unsigned)s.micEnvelope,
                  (unsigned)s.micPeak, s.talking ? 1 : 0, s.radarOk ? 1 : 0, s.ownerPresent ? 1 : 0,
                  s.ownerMoving ? 1 : 0, (unsigned)s.ownerDistCm, (unsigned)s.ownerEnergy, (double)s.vbat,
                  (unsigned)s.battPct, s.charging ? 1 : 0, s.fakeButton ? 1 : 0, s.motorsBusy ? 1 : 0);
}

void Console::cmdSensors(uint8_t argc, char** argv) {
  if (d_.sensors == nullptr) {
    err("sensors", "not_ready");
    return;
  }
  if (argc == 1) {
    printSensors();
    ok("sensors");
    return;
  }
  if (strcasecmp(argv[1], "stop") == 0) {
    watchMs_ = 0;
    ok("sensors stop");
    return;
  }
  long ms = 0;
  if (strcasecmp(argv[1], "watch") == 0 && argc >= 3 && parseInt(argv[2], ms) && ms > 0) {
    if (ms < SENSORS_WATCH_MIN_MS) ms = SENSORS_WATCH_MIN_MS;
    if (ms > 60000) ms = 60000;
    watchMs_ = (uint32_t)ms;
    watchAt_ = millis();
    ok("sensors watch %ld", ms);
    return;
  }
  err("sensors", "usage:_sensors_|_sensors_watch_<ms>_|_sensors_stop");
}

void Console::cmdSwitch(uint8_t argc, char** argv) {
  const char* what = argv[0];
  if (argc < 2 || (!isOn(argv[1]) && !isOff(argv[1]))) {
    err(what, "usage:_on_or_off");
    return;
  }
  const bool on = isOn(argv[1]);
  if (strcasecmp(what, "events") == 0) {
    diag.setEvents(on);
    ok("events %s", on ? "on" : "off");
  } else if (strcasecmp(what, "brain") == 0) {
    if (d_.selftest != nullptr && d_.selftest->running()) {
      err("brain", "selftest_running");       // the self-test resumes the brain itself
      return;
    }
    if (post(CmdId::Pause, on ? 0 : 1)) ok("brain %s", on ? "on" : "off");
    else err("brain", "brain_busy");
  } else {
    if (d_.cfg != nullptr) d_.cfg->filmMode = on;
    if (post(CmdId::FilmMode, on ? 1 : 0)) ok("film %s", on ? "on" : "off");
    else err("film", "brain_busy");
  }
}

void Console::cmdPrank(uint8_t argc, char** argv) {
  if (argc < 2) {
    err("prank", "usage:_prank_<name>");
    return;
  }
  if (!readTelemetry()) {
    err("prank", "not_ready");
    return;
  }
  const PrankStat* found = nullptr;
  const uint8_t n = tm_->prankCount < MAX_PRANKS ? tm_->prankCount : MAX_PRANKS;
  for (uint8_t i = 0; i < n; i++) {
    if (strcasecmp(tm_->pranks[i].name, argv[1]) == 0) found = &tm_->pranks[i];
  }
  if (found == nullptr) err("prank", "unknown_prank,_type_pranks");
  else if (tm_->paused) err("prank", "brain_is_off,_type_brain_on");
  else if (d_.updating != nullptr && d_.updating()) err("prank", "firmware_update_running");
  else if (found->wheels && d_.cfg != nullptr && !d_.cfg->wheelsEnabled) err("prank", "wheels_are_off_in_the_settings");
  else if (tm_->state == State::Held || tm_->state == State::Falling) err("prank", "robot_is_not_on_the_desk");
  else if (post(CmdId::ForcePrank, 0, found->name)) ok("prank %s", found->name);
  else err("prank", "brain_busy");
}

void Console::cmdSay(uint8_t argc, char** argv) {
  if (argc < 2) {
    err("say", "usage:_say_<sound>");
    return;
  }
  Sound s = soundFromName(argv[1]);
  long i = 0;
  if (s == Sound::None && parseInt(argv[1], i) && i > 0 && i < (long)Sound::_Count) s = (Sound)i;
  if (s == Sound::None) {
    err("say", "unknown_sound");
    return;
  }
  const bool wav = d_.audio != nullptr && d_.audio->hasWav(s);
  const bool enabled = d_.audio == nullptr || d_.audio->enabled();
  if (post(CmdId::Say, 0, soundName(s))) ok("say %s wav=%d sound_setting=%d", soundName(s), wav ? 1 : 0, enabled ? 1 : 0);
  else err("say", "brain_busy");
}

void Console::cmdFace(uint8_t argc, char** argv) {
  if (argc < 2) {
    err("face", "usage:_face_<expression>");
    return;
  }
  long i = expressionFromName(argv[1]);
  if (i < 0 && !(parseInt(argv[1], i) && i >= 0 && i < (long)Expression::_Count)) {
    err("face", "unknown_expression");
    return;
  }
  if (post(CmdId::Express, (int32_t)i)) ok("face %s", expressionName((Expression)i));
  else err("face", "brain_busy");
}

void Console::cmdGesture(uint8_t argc, char** argv) {
  if (argc < 2) {
    err("gesture", "usage:_gesture_<name_or_number>");
    return;
  }
  long i = gestureFromName(argv[1]);
  if (i < 0 && !(parseInt(argv[1], i) && i >= 0 && i < (long)Gesture::_Count)) {
    err("gesture", "unknown_gesture");
    return;
  }
  if (post(CmdId::Gesture, (int32_t)i)) ok("gesture %s", gestureName((Gesture)i));
  else err("gesture", "brain_busy");
}

void Console::cmdManeuver(uint8_t argc, char** argv) {
  if (argc < 2) {
    err("man", "usage:_man_<name_or_number>_[param]");
    return;
  }
  long i = maneuverFromName(argv[1]);
  if (i < 0 && !(parseInt(argv[1], i) && i > 0 && i < (long)Maneuver::_Count)) {
    err("man", "unknown_maneuver");
    return;
  }
  if (i == 0) {
    err("man", "unknown_maneuver");
    return;
  }
  float param = 0;
  if (argc >= 3 && !parseFloat(argv[2], param)) {
    err("man", "param_is_not_a_number");
    return;
  }
  if ((Maneuver)i != Maneuver::Stop) {
    if (d_.cfg != nullptr && !d_.cfg->wheelsEnabled) {
      err("man", "wheels_are_off_in_the_settings");
      return;
    }
    if (d_.updating != nullptr && d_.updating()) {
      err("man", "firmware_update_running");
      return;
    }
  }
  char text[sizeof(Command::text)];
  snprintf(text, sizeof(text), "%.2f", (double)param);
  if (post(CmdId::Maneuver, (int32_t)i, text)) ok("man %s param=%s", maneuverName((Maneuver)i), text);
  else err("man", "brain_busy");
}

void Console::cmdDrive(uint8_t argc, char** argv) {
  float l = 0, r = 0;
  long ms = 0;
  if (argc < 4 || !parseFloat(argv[1], l) || !parseFloat(argv[2], r) || !parseInt(argv[3], ms)) {
    err("drive", "usage:_drive_<l>_<r>_<ms>");
    return;
  }
  if (d_.motion == nullptr) {
    err("drive", "not_ready");
    return;
  }
  l = clampf(l, -1.f, 1.f);
  r = clampf(r, -1.f, 1.f);
  if (l == 0.f && r == 0.f) {
    driveOn_ = false;
    d_.motion->stop();
    ok("drive stop");
    return;
  }
  if (d_.cfg != nullptr && !d_.cfg->wheelsEnabled) {
    err("drive", "wheels_are_off_in_the_settings");
    return;
  }
  if (d_.updating != nullptr && d_.updating()) {
    err("drive", "firmware_update_running");
    return;
  }
  if (ms < (long)kDriveMinMs) ms = (long)kDriveMinMs;
  if (ms > CONSOLE_DRIVE_MAX_MS) ms = CONSOLE_DRIVE_MAX_MS;
  d_.motion->drive(l, r);
  driveOn_ = true;
  driveStopAt_ = millis() + (uint32_t)ms;
  ok("drive l=%.2f r=%.2f ms=%ld", (double)l, (double)r, ms);
}

void Console::cmdServo(uint8_t argc, char** argv) {
  long ch = 0;
  float deg = 0;
  if (argc < 3 || !parseInt(argv[1], ch) || !parseFloat(argv[2], deg) || ch < 0 || ch >= SERVO_COUNT ||
      deg < 0.f || deg > 180.f) {
    err("servo", "usage:_servo_<ch_0..5>_<deg_0..180>");
    return;
  }
  if (d_.motion == nullptr || d_.servos == nullptr || !d_.servos->ok()) {
    err("servo", "pca9685_not_found");
    return;
  }
  d_.motion->rawServo((uint8_t)ch, deg);
  ok("servo ch=%ld deg=%.1f", ch, (double)deg);
}

void Console::cmdSelfTest(uint8_t argc, char** argv) {
  if (d_.selftest == nullptr) {
    err("selftest", "not_ready");
    return;
  }
  uint32_t mask = 0;
  bool force = false;
  for (uint8_t i = 1; i < argc; i++) {
    if (strcasecmp(argv[i], "force") == 0) {
      force = true;
    } else if (strcasecmp(argv[i], "all") == 0) {
      mask |= SelfTest::kDefault;
    } else {
      const int m = SelfTest::moduleFromName(argv[i]);
      if (m < 0) {
        err("selftest", "unknown_module,_type_help");
        return;
      }
      mask |= 1u << m;
    }
  }
  if (mask == 0) mask = SelfTest::kDefault;
  if (force && (mask & SelfTest::kMotors) == 0) {
    err("selftest", "force_goes_with_motors_only");
    return;
  }
  const SelfTest::Start st = d_.selftest->start(mask, force);
  if (st == SelfTest::Start::Ok) ok("selftest started modules=0x%05lx", (unsigned long)mask);
  else err("selftest", SelfTest::startName(st));
}

void Console::cmdCal(uint8_t argc, char** argv) {
  if (argc < 2 || d_.sensors == nullptr || d_.cfg == nullptr) {
    err("cal", "usage:_cal_cliff_|_cal_touch");
    return;
  }
  if (strcasecmp(argv[1], "cliff") == 0) {
    if (!d_.sensors->calibrateCliff()) {
      err("cal cliff", "refused:_the_wheels_turn_or_the_sensor_task_is_busy");
      return;
    }
    CliffSensors& c = d_.sensors->cliff();
    const bool saved = d_.saveSettings != nullptr && d_.saveSettings(*d_.cfg);
    diag.printfLong(kLineWaitMs,
                    "[CAL] cliff accepted=%d fl_base=%u fl_thr=%u fr_base=%u fr_thr=%u rear_base=%u "
                    "rear_thr=%u saved=%d",
                    c.allCalibrated() ? 1 : 0, (unsigned)c.baseline(0), (unsigned)c.threshold(0),
                    (unsigned)c.baseline(1), (unsigned)c.threshold(1), (unsigned)c.baseline(2),
                    (unsigned)c.threshold(2), saved ? 1 : 0);
    if (c.allCalibrated()) ok("cal cliff");
    else err("cal cliff", "rejected:_a_sensor_does_not_see_the_desk_(thr=0)");
    return;
  }
  if (strcasecmp(argv[1], "touch") == 0) {
    if (!d_.sensors->recalibrateTouch()) {
      err("cal touch", "refused:_the_wheels_turn_or_the_sensor_task_is_busy");
      return;
    }
    TouchPads& t = d_.sensors->touch();
    diag.printfLong(kLineWaitMs, "[CAL] touch pct=%u head_base=%lu back_base=%lu nose_base=%lu",
                    (unsigned)t.thresholdPct(), (unsigned long)t.baseline(0), (unsigned long)t.baseline(1),
                    (unsigned long)t.baseline(2));
    ok("cal touch");
    return;
  }
  err("cal", "usage:_cal_cliff_|_cal_touch");
}

void Console::cmdReboot() {
  if (d_.updating != nullptr && d_.updating()) {
    err("reboot", "firmware_update_running");
    return;
  }
  driveOn_ = false;
  if (d_.motion) d_.motion->stop();
  post(CmdId::StopPrank);
  ok("reboot");
  flushLog();
  vTaskDelay(pdMS_TO_TICKS(kRebootDelay));
  Serial.flush();
  ESP.restart();
}

// ================================================================ network edges

void Console::watchNet() {
  if (d_.wifi == nullptr) return;
  const bool up = d_.wifi->connected();
  const bool ap = d_.wifi->apMode();
  if (!netSeen_) {                         // the boot report has printed the state at boot
    netSeen_ = true;
    prevUp_ = up;
    prevAp_ = ap;
    return;
  }
  if (up != prevUp_) {
    prevUp_ = up;
    if (up) {
      diag.printf("[NET] wifi up ip=%s rssi=%d host=%s.local", d_.wifi->ip().c_str(), (int)WiFi.RSSI(),
                  d_.cfg != nullptr ? d_.cfg->hostname : "troll");
    } else {
      diag.printf("[NET] wifi down");
    }
  }
  if (ap != prevAp_) {
    prevAp_ = ap;
    if (ap) {
      diag.printf("[NET] ap up name=%s ip=%s", d_.wifi->apSsid().c_str(), WiFi.softAPIP().toString().c_str());
    } else {
      diag.printf("[NET] ap down");
    }
  }
}

}  // namespace troll
