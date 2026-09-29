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

static uint32_t rngSource() { return esp_random(); }

static void brainTask(void*) {
  const TickType_t period = pdMS_TO_TICKS(1000 / TASK_BRAIN_HZ);
  TickType_t last = xTaskGetTickCount();
  uint32_t lastTelemetry = 0, lastSecond = 0;
  static Telemetry tm;   // big struct, keep it off the stack
  for (;;) {
    const uint32_t now = millis();

    Event e;
    while (events.receive(e, 0)) brain.onEvent(e, now);
    Command c;
    while (commands.receive(c)) brain.command(c, now);

    brain.tick(sensors.snapshot(), now);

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
    if (power.pending()) {
      brain.save();
      audio.stop();
      face.setScreen(false);
      motion.relax();
      vTaskDelay(pdMS_TO_TICKS(600));   // let the servos settle and the last log line out
      power.enterDeepSleep();
    }
    vTaskDelayUntil(&last, period);
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);   // USB CDC needs a moment
  log_i("Troll Bot fw %s", TROLL_FW_VERSION);

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ_HZ);
  if (!LittleFS.begin(true)) log_e("LittleFS mount failed — no wav sounds");

  store.begin();
  loadSettings(settings);
  rng.next = rngSource;
  events.begin();
  commands.begin();
  telemetryShare.begin();
  power.begin();

  // Face first so the robot looks alive while the rest boots.
  face.begin();
  face.setExpression(Expression::Asleep, 0);
  face.startTask();

  buzzer.begin();
  speaker.begin();
  audio.begin(buzzer, speaker, settings.soundEnabled, settings.volume);
  audio.startTask();

  // Blocking calibration: the robot must stand still on the desk facing the owner.
  if (!sensors.begin(settings)) log_e("IMU missing — falls, shakes and heading are disabled");

  motors.begin();
  servos.begin();
  motion.begin(motors, servos, sensors);

  wifi.begin(settings);
  telegram.begin(settings);
  bleHid.begin(BLE_DEVICE_NAME);
  bleHid.setEnabled(settings.hidEnabled);
  comms.begin(settings, wifi, telegram, bleHid);
  panel.begin(settings, sensors, wifi, bleHid, telegram, audio, motion, store);

  registerAllPranks(brain);
  brain.begin(millis());

  sensors.startTask();
  motion.startTask();
  comms.startTask();
  xTaskCreatePinnedToCore(brainTask, "brain", TASK_BRAIN_STACK, nullptr, TASK_PRIO_BRAIN, nullptr,
                          CORE_REALTIME);

  face.setExpression(Expression::Neutral, 800);
  audio.play(Sound::ChirpUp);
  log_i("boot done, free heap %u, psram %u", ESP.getFreeHeap(), ESP.getFreePsram());
}

void loop() {
  vTaskDelete(nullptr);   // everything runs in its own task
}
