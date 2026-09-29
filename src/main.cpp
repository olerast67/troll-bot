// Troll Bot — entry point. Builds the body, wires the brain, starts the tasks.
//
// Tasks (see config.h for stacks / priorities / cores):
//   sensors  100 Hz  core 1  reads everything, fuses, posts events
//   motion    50 Hz  core 1  servos easing, gestures, maneuvers, cliff safety
//   brain     50 Hz  core 1  events + snapshot → decisions
//   face      30 fps core 1  renders the eyes
//   audio            core 0  buzzer sequences, wav streaming
//   comms            core 0  Wi-Fi, OTA, Telegram, BLE housekeeping
#include <Arduino.h>
#include <Wire.h>
#include <LittleFS.h>
#include "config.h"
#include "core/types.h"
#include "core/brain.h"
#include "pranks/registry.h"
#include "hal/event_bus.h"
#include "hal/sensors.h"
#include "hal/battery.h"
#include "hal/radar.h"
#include "hal/touch.h"
#include "hal/motors.h"
#include "hal/servos.h"
#include "hal/motion.h"
#include "hal/face.h"
#include "hal/buzzer.h"
#include "hal/speaker.h"
#include "hal/audio.h"
#include "hal/power.h"
#include "web/settings_store.h"
#include "web/wifi_mgr.h"
#include "web/panel.h"
#include "web/telegram.h"
#include "web/ble_hid.h"
#include "web/comms.h"
#include "web/ota.h"

using namespace troll;

static Settings         settings;
static NvsStore         store;
static SensorHub        sensors;
static Motors           motors;
static Servos           servos;
static MotionController motion;
static Face             face;
static Buzzer           buzzer;
static Speaker          speaker;
static AudioEngine      audio;
static Power            power;
static WifiManager      wifi;
static Telegram         telegram;
static BleHid           bleHid;
static Comms            comms;
static WebPanel         panel;

static Rng    rng;
static IRobot robot{face, motion, audio, comms, store, power};
static Brain  brain(robot, settings, rng);

static constexpr uint16_t kPasswordShowMs     = 15000;   // device password on the screen
static constexpr float    kProbeCriticalHystV = 0.10f;   // same release step as hal/battery.cpp

static uint32_t rngSource() { return esp_random(); }

// The brain asked for deep sleep. The goodbye (sound, Telegram line) may still be on its way
// out: wait for it, but not for ever, then park the body and sleep. Returns only while waiting.
static void deepSleepWhenParked(uint32_t now) {
  static uint32_t since = 0;
  if (since == 0) since = now ? now : 1;
  const bool waiting = audio.busy() || !comms.idle();
  if (waiting && now - since < (uint32_t)DEEP_SLEEP_PARK_MAX_MS) return;

  brain.save();
  audio.stop();
  face.setScreen(false);
  motion.stop();
  motion.relax();
  vTaskDelay(pdMS_TO_TICKS(600));   // let the servos settle and the last log line out
  sensors.stopTask();               // nobody else may read the touch pads while the wake is armed
  power.enterDeepSleep();
}

static void brainTask(void*) {
  const TickType_t period = pdMS_TO_TICKS(1000 / TASK_BRAIN_HZ);
  TickType_t last = xTaskGetTickCount();
  uint32_t lastTelemetry = 0, lastSecond = 0;
  bool prevAp = false;
  static Telemetry tm;   // big struct, keep it off the stack
  for (;;) {
    const uint32_t now = millis();

    // The microphone hears the buzzer and the speaker: tell the sensor hub (it adds the tail).
    sensors.setSelfNoise(NoiseSource::Audio, audio.busy());

    bool showPassword = false;
    Event e;
    while (events.receive(e, 0)) {
      brain.onEvent(e, now);
      if (e.type == Ev::FakeButtonLong) {   // owner action: bring the access point up
        wifi.requestAp();
        showPassword = true;
      }
    }
    Command c;
    while (commands.receive(c)) brain.command(c, now);

    brain.tick(sensors.snapshot(), now);

    // The access point came up (first setup, no network at boot, long press): the owner needs
    // the password, and the screen is the only place that shows it without a cable.
    const bool ap = wifi.apMode();
    if (ap && !prevAp) showPassword = true;
    prevAp = ap;
    if (showPassword && !power.pending()) {
      face.setScreen(true);
      face.showText(devicePassword(), kPasswordShowMs);
    }

    if (now - lastSecond >= 1000) {
      lastSecond = now;
      Event t; t.type = Ev::Tick1s; t.t = now;
      brain.onEvent(t, now);
    }
    if (now - lastTelemetry >= 500) {
      lastTelemetry = now;
      brain.telemetry(tm, now);
      telemetryShare.publish(tm);
    }
    if (power.pending()) deepSleepWhenParked(now);
    vTaskDelayUntil(&last, period);
  }
}

// The deep-sleep timer woke the chip, nobody touched the robot. Look around without a sound,
// without moving a servo and without Wi-Fi, and go back to sleep unless there is a reason to
// get up. Returns only when the firmware should boot for real.
static void timerWakeProbe() {
  TouchPads::setWakeThresholdPct(settings.touchThresholdPct);

  static Battery batt;
  batt.begin();
  if (batt.present() && !batt.charging() && batt.volts() < VBAT_CRITICAL + kProbeCriticalHystV) {
    log_i("probe: battery still empty (%.2f V), back to sleep", batt.volts());
    power.requestDeepSleep(DEEP_SLEEP_WAKE_CRITICAL_MS);
    power.enterDeepSleep();
  }

  static Radar radar;
  radar.begin();
  uint8_t  hits = 0;
  uint32_t seenFrame = 0;
  const uint32_t t0 = millis();
  while (millis() - t0 < (uint32_t)DEEP_SLEEP_PROBE_RADAR_MS && hits < DEEP_SLEEP_PROBE_HITS) {
    radar.update(millis());
    if (radar.lastFrameAt() != seenFrame) {   // one verdict per frame
      seenFrame = radar.lastFrameAt();
      hits = radar.present() ? (uint8_t)(hits + 1) : 0;
    }
    delay(10);
  }
  if (hits >= DEEP_SLEEP_PROBE_HITS) {
    log_i("probe: somebody is here, waking up");
    return;
  }
  // Nobody there, or no radar to tell: a touch on the head is what wakes the robot then.
  log_i("probe: %s, back to sleep", radar.ok() ? "nobody here" : "no radar");
  power.requestDeepSleep(DEEP_SLEEP_WAKE_MS);
  power.enterDeepSleep();
}

void setup() {
  Serial.begin(115200);
  Serial.setDebugOutput(true);   // route log_i/log_w/log_e to the native USB port
  delay(300);   // USB CDC needs a moment
  log_i("Troll Bot fw %s", TROLL_FW_VERSION);

  power.begin();   // switches the module rails on, must come before any bus is used
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ_HZ);
  if (!LittleFS.begin(true)) log_e("LittleFS mount failed — no wav sounds");

  store.begin();
  loadSettings(settings);
  rng.next = rngSource;
  events.begin();
  commands.begin();
  telemetryShare.begin();
  const bool byTimer = power.wokeByTimer();
  if (byTimer) timerWakeProbe();   // does not return when the robot goes back to sleep

  // Face first so the robot looks alive while the rest boots.
  face.begin();
  face.setExpression(Expression::Asleep, 0);
  face.startTask();

  buzzer.begin();
  speaker.begin();
  audio.begin(buzzer, speaker, settings.soundEnabled, settings.volume);
  audio.startTask();

  // Blocking, 1..8 s: waits until the robot has been put down (the power switch is underneath),
  // then calibrates gyro, touch and the edge sensors. Not put down in time: the calibration
  // happens at the first rest and the wheels stay blocked until then.
  if (!sensors.begin(settings)) log_e("IMU missing — falls, shakes and heading are disabled");

  motors.begin();
  servos.begin();
  motion.begin(motors, servos, sensors);
  motion.setWheelsEnabled(settings.wheelsEnabled);
  motion.setInhibit(otaInProgress);   // no driving while flash is being written

  wifi.begin(settings);
  telegram.begin(settings);
  bleHid.begin(BLE_DEVICE_NAME);
  bleHid.setEnabled(settings.hidEnabled);
  comms.begin(settings, wifi, telegram, bleHid);
  panel.begin(settings, sensors, wifi, bleHid, telegram, audio, motion, store);

  registerAllPranks(brain);
  brain.begin(millis(), byTimer);   // a timer wake is not "somebody switched me on"

  sensors.startTask();
  motion.startTask();
  comms.startTask();
  xTaskCreatePinnedToCore(brainTask, "brain", TASK_BRAIN_STACK, nullptr, TASK_PRIO_BRAIN, nullptr,
                          CORE_REALTIME);

  face.setExpression(Expression::Neutral, 800);
  if (!byTimer) audio.play(Sound::ChirpUp);   // the clock is not set yet: no noise on a timer wake
  log_i("boot done, free heap %u, psram %u", ESP.getFreeHeap(), ESP.getFreePsram());
}

void loop() {
  vTaskDelete(nullptr);   // everything runs in its own task
}
