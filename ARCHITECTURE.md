# Troll Bot — firmware architecture

A small desk robot whose only job is to be a jerk to its owner: it pushes things off the
desk, beeps at random, plays dead, refuses to switch off, turns away when petted, and learns
which of these annoys *this* owner the most. Everyone builds cute robots; this one is a cat
in a robot body.

This file is the contract every module is written against. Headers under `src/` are the
source of truth for signatures; this file explains intent, threading and behaviour.

## 1. Character rules (drive every design decision)

1. **Slow and with eye contact.** Fast looks mechanical; slow while staring at you looks like a
   cat. Every prank has a "beat" before the payoff: squint, glance at the owner, pause 0.5–1.5 s.
2. **Contrast of attention.** Petted → turns away. Ignored → seeks attention.
3. **Grudge survives reboots.** Shakes and lifts raise `grudge`, stored in NVS.
4. **Unpredictable timing.** Intervals are exponentially distributed (`Rng::expo`), never fixed.
5. **Waves, not a constant drip.** After a big prank `fatigue` rises and the robot rests.
6. **Mean, never dangerous.** Nothing is broken, no real data touched, quiet hours by default,
   a `toxicity` dial 0–3.
7. **It learns.** Every prank is an arm of a multi-armed bandit. After a prank the robot watches
   20 s for a reaction (touch, shake, lift, shout, clap, owner leaning in, fake button). Reaction →
   that prank's `learned` weight goes up, silence → down. Weights persist.

## 2. Hardware

ESP32-S3-DevKitC-1 **N16R8** (16 MB flash, 8 MB octal PSRAM). All pins in `src/config.h`.

### 2.1 Build variants

Two robots, one code base. `-DTROLL_LITE=1` (environment `esp32s3_lite`) builds the **Lite**
robot: no chassis. `src/config.h` turns that one define into five feature flags and nothing
else in the tree looks at `TROLL_LITE`:

| Flag | Full | Lite | What it switches |
|---|---|---|---|
| `HAS_WHEELS` | 1 | 0 | `Motors` becomes an inert class, `MotionController::wheelsLocked()` is always true, `Settings::wheelsEnabled` defaults to and is forced false by the settings loader, the chassis pranks (`cat_mug`, `edge_peek`, `sneak`) are not compiled, `dodge` / `phone_vib` take their head-and-ears branch, the panel hides every wheel control, the self-test skips `motors`. |
| `HAS_CLIFF` | 1 | 0 | `CliffSensors` becomes an inert class (every sensor reads "desk", counts as calibrated); "lifted" comes from the IMU alone (6.13); the self-test skips `cliff`. |
| `HAS_PAW` `HAS_JAW` `HAS_TAIL` | 1 | 0 | `SRV_PRESENT(ch)`: the motion task never writes the channel, the self-test skips it. Gestures are written once and simply have no paw / jaw / tail to move. |

The pins freed in Lite are listed in `config.h` next to the blocks that use them (GPIO 4, 5, 6,
15, 16, 17, 18) and stay documented as free in `docs/wiring.md`. `TROLL_VARIANT_NAME`
("full" / "lite") goes into the `[BOOT]` and `[STATUS]` lines and into `/api/state`.

Lite hardware: ESP32-S3, 128×128 display, MPU6050, buzzer, speaker, 3 touch pads, LD2410C,
VL53L0X, PCA9685 with 3 servos (head pan, ear L, ear R). The table below is the Full robot.

| Module | Bus / pins | Role |
|---|---|---|
| 128×128 TFT (ST7735S; SSD1351 by build flag) | SPI 40/41/42/39/38 | the face |
| MPU6050 | I2C 8/9 | fall, shake, flip, lift, heading (gyro yaw) |
| VL53L0X | I2C | object in front of the paw, owner leaning in, hand approaching |
| PCA9685 | I2C | 6 servos: head pan, paw, jaw, ear L, ear R, tail |
| 2× N20 + DRV8833 | 15/16/17/18 PWM | wheels |
| 3× TCRT5000 | ADC1 4/5/6 | desk edge (FL, FR, rear) |
| MAX4466 | ADC1 7 | claps, shouting, talking |
| Battery divider | ADC1 1 | 1S LiPo |
| Touch pads ×3 | T10/T11/T12 | head, back, nose |
| Passive buzzer | 2 (LEDC) | beeps, smoke-detector chirp, fallback for every sound |
| MAX98357A | I2S 13/14/48 | wav: scream, hehe, laugh, fart, notification… |
| LD2410C radar | UART1 21/47 | owner present / distance, even when sitting still |
| BOOT button | GPIO 0 | the fake power button |

Mechanical conventions: robot frame x forward, y left, z up. Head pan servo: 0 = straight
ahead. The paw is mounted front-right and sweeps outward to the right; therefore the robot
follows the desk edge **with the edge on its right side**. At boot the robot faces the owner:
heading 0 = owner direction. Radar gives distance only, no angle.

## 3. Build environment and API cheat sheet

PlatformIO with the **pioarduino** platform → Arduino-ESP32 **3.x** (ESP-IDF 5.x). C++17.
Use the 3.x APIs, not the 2.x ones:

```cpp
// LEDC (PWM) — pin-based API
ledcAttach(pin, freqHz, resolutionBits);   ledcWrite(pin, duty);   ledcWriteTone(pin, hz);   ledcDetach(pin);
// Touch (S3: value RISES on touch)
uint32_t v = touchRead(pin);   touchSleepWakeUpEnable(pin, threshold);   esp_sleep_enable_touchpad_wakeup();
// ADC
analogReadResolution(12); analogSetPinAttenuation(pin, ADC_11db); uint32_t mv = analogReadMilliVolts(pin); int raw = analogRead(pin);
// I2S (new driver)
#include <ESP_I2S.h>
I2SClass i2s; i2s.setPins(bclk, ws, dout, -1, -1);
i2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
i2s.write((uint8_t*)buf, bytes);   i2s.end();
// UART1
HardwareSerial RadarSerial(1); RadarSerial.begin(256000, SERIAL_8N1, PIN_RADAR_RX, PIN_RADAR_TX);
// I2C
Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ_HZ);   // done once in main.cpp
// NVS
Preferences p; p.begin("brain", false); p.putFloat("cat_mug", 0.7f);   // keys ≤ 15 chars
// FS
LittleFS.begin(true); File f = LittleFS.open("/sounds/scream.wav", "r");
// RTOS
xTaskCreatePinnedToCore(fn, "name", stack, arg, prio, &handle, core); vTaskDelayUntil(&last, pdMS_TO_TICKS(10));
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED; portENTER_CRITICAL(&mux); ... portEXIT_CRITICAL(&mux);
// Random / time / logs
esp_random();  millis();  log_i("..%d", x); log_w(); log_e();
// Deep sleep
esp_sleep_enable_timer_wakeup(us); esp_deep_sleep_start(); esp_sleep_get_wakeup_cause();
// Wi-Fi
WiFi.mode(WIFI_STA); WiFi.begin(ssid, pass); WiFi.onEvent(cb); WiFi.softAP(ssid, pass); MDNS.begin(host);
configTime(0, 0, "pool.ntp.org"); time_t t = time(nullptr); struct tm tm; localtime_r(&t, &tm);
// Async web (ESP32Async fork)
AsyncWebServer server(80);
server.on("/api/state", HTTP_GET, [](AsyncWebServerRequest* r){ r->send(200, "application/json", s); });
server.on("/api/x", HTTP_POST, [](AsyncWebServerRequest* r){ r->send(200); }, nullptr,
          [](AsyncWebServerRequest* r, uint8_t* data, size_t len, size_t index, size_t total){ /* body */ });
// LovyanGFX: a custom LGFX class deriving lgfx::LGFX_Device with lgfx::Bus_SPI + lgfx::Panel_ST7735S.
```

Compile-time switches: `TROLL_PANEL_ST7735` (default) / `TROLL_PANEL_SSD1351`; `TROLL_NATIVE`
is defined for the host build (core + pranks only); `TROLL_LITE` selects the Lite robot (2.1)
and is read only by `config.h`. The host tests run twice: `native` (Full) and `native_lite`.

## 4. Threading model

| Task | Core | Prio | Rate | Owns |
|---|---|---|---|---|
| sensors | 1 | 4 | 100 Hz | every sensor driver; publishes `SensorSnapshot`; posts `Ev` |
| motion | 1 | 3 | 50 Hz | servos easing, gestures, maneuvers, cliff safety, motors |
| brain | 1 | 2 | 50 Hz | `Brain::onEvent/tick/command`; publishes `Telemetry` |
| face | 1 | 1 | 30 fps | rendering |
| audio | 0 | 1 | event-driven | buzzer sequencer, wav streaming |
| comms | 0 | 1 | ~20 Hz | Wi-Fi manager, OTA, NTP, connectivity events |
| console | 0 | 1 | 50 Hz | serial console; the only writer of the tagged log lines to the USB port |
| selftest | 0 | 1 | on demand | one self-test run, then the task deletes itself |
| async_tcp | 0 | — | — | web panel callbacks (library task) |

Rules:
* **The brain and the pranks never block.** No `delay`, no I/O, no `millis()` — they get `now`.
  They only call `IRobot` methods, which store a target or enqueue and return.
* Every module that exposes methods to another task guards its shared state with a
  `portMUX_TYPE` critical section (tiny copies) or a FreeRTOS queue. Never hold a critical
  section across I/O.
* `SensorHub::snapshot()` returns a copy; the sensor task writes `shared_` under `mux_`.
* Web callbacks run on the async_tcp task: they read `telemetryShare`, read `sensors.snapshot()`,
  and post to `commands`. They never touch `Brain` directly. The serial console follows the
  same rule from its own task.
* Tagged log lines (section 9) are produced with `diag.printf()` / `IRobot::log`: the line goes
  into a ring buffer and the call returns at once. Only the console task writes to the port.
* The self-test may block, but only in its own task and only with the brain paused
  (`CmdId::Pause`, 6.12). It never turns the wheels unless asked to, see section 9.
* Every task loop must yield (`vTaskDelayUntil` / queue wait) — the task watchdog is on.
* No dynamic allocation in the 50/100 Hz loops. Big buffers (sprite, wav chunk) go to PSRAM via
  `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)` or `ps_malloc`.
* Deep sleep is requested through `IPower`. `main.cpp` then waits until the audio engine is
  silent and `Comms::idle()` is true (no firmware update being written; at most `DEEP_SLEEP_PARK_MAX_MS`), parks the body, parks
  the sensor task (`SensorHub::stopTask()`) and calls `enterDeepSleep()`. See 6.10.
* The robot must not hear or see itself. `main.cpp` reports `AudioEngine::busy()` and the motion
  task reports gestures and eased servo moves through `SensorHub::setSelfNoise()`; the wheels
  are reported through `setMotorsBusy()`. While any of them is on, and 400 ms after, the
  microphone is muted (envelope and peak read 0, no Clap / Loud / Talking). The radar verdict is
  frozen while the wheels turn and 1.5 s after. The idle head breathing is not reported.
* The wheels turn only on a sensor snapshot younger than `CLIFF_SNAPSHOT_MAX_AGE_MS`. See 6.11.

## 5. Module map and ownership

```
src/
  config.h                 pins, constants — shared, read-only for modules
  main.cpp                 wiring (written; modules must match its calls)
  core/                    PURE C++ (also compiled on the host)
    types.h robot_api.h prank.h brain.h        contracts (written)
    brain.cpp              layers, states, scheduling, learning, mood, telemetry
    names.cpp              soundName/soundFromName/stateName/expressionName
  pranks/                  PURE C++, one file per prank + registry.cpp, pranks.h (classes and
                           shared helpers), strings_ru.h (face captions). cat_mug, edge_peek,
                           sneak compile only with HAS_WHEELS; registry.cpp lists them under it.
  hal/                     Arduino / ESP-IDF drivers
    event_bus.cpp  imu.cpp touch.cpp cliff.cpp mic.cpp battery.cpp tof.cpp radar.cpp sensors.cpp
    motors.cpp servos.cpp motion.cpp
    display_config.h face.cpp
    buzzer.cpp speaker.cpp audio.cpp
    power.cpp
    diag.cpp               ring buffer for the tagged log lines, sink for the brain's log
    console.cpp            serial console task, writes the ring to the USB port
    selftest.cpp           module-by-module self-test, results for the log and the panel
  web/
    settings_store.cpp wifi_mgr.cpp ota.cpp comms.cpp
    panel.cpp panel_html.h (embedded page)
test/common/mock_robot.h            recording doubles for every IRobot interface
test/common/sim_robot.h             simulated body in simulated time (maneuvers, gestures,
                                    sounds, scripted sensors, one trace of every body call)
test/test_brain/test_brain.cpp      host unit tests (Unity) for the brain, mock IRobot
test/test_pranks/test_pranks.cpp    host unit tests for the real pranks (17 Full / 14 Lite), simulated body
tools/gen_sounds.py                 synthesises data/sounds/*.wav (no numpy)
tools/troll_console.py              sends one console command over USB and prints the answer
data/sounds/                        wav files (generated, git-ignored)
hardware/                           schematics and enclosure models (nothing published yet)
docs/ (RU) docs/en/ (EN)            parts list, wiring, flashing, first boot, pranks, web panel,
                                    troubleshooting, testing
README.md (RU) README.en.md
```

## 6. Behaviour specification

### 6.1 States (`State`)

`Boot → Idle`. `Sleep` when the owner is absent longer than `sleepAfterMin` (screen off,
servos relaxed, no pranks; wakes on any event that means a person: touch, radar arrival, clap,
lift). `Scheming` is the 1–3 s beat before a prank (Scheming expression, `Hehe`, glance at the
owner). `Prank` while one runs. `Reflex` while a reflex choreography plays (≤ 4 s). `Held` while
lifted. `Falling` during free-fall. `Dead` after landing until touched (or 60 s). `Offended` after
a shake / being put down: 30–90 s of turned-away sulking, ignores petting. `LowBattery`: yawns,
sleepy face, complains, no pranks; critical → says goodbye, deep sleep follows 10 s later
(6.10). `LowBattery` is level-triggered: below `VBAT_LOW` for 3 s while idle, so it comes back
after Dead, Flipped, a forced prank or a lost event. A commanded Sleep (panel) is a normal
sleep; deep sleep follows only `deepSleepAfterMin` after the owner has left.

### 6.2 Mood dynamics (per second)

* `boredom` +0.15/s while the owner is present and nobody touches the robot; +0.05/s when absent;
  −30 when a prank starts; −10 on any touch.
* `grudge` +20 shake, +15 lift, +10 put down roughly (bump), +5 fake button; −0.02/s decay;
  −2 per petting touch (it forgives, grudgingly).
* `boldness` +8 when a prank got a reaction, −5 when it did not; −3 when shouted at *during*
  Offended; drifts toward 50 at 0.01/s.
* `fatigue` +25 after a wheels prank, +10 after a sound prank; −0.1/s decay.
* All clamped 0..100. Saved to NVS every 5 min and on `save()`.

### 6.3 Scheduling

* Mean interval by toxicity: 0 → never, 1 → 30 min, 2 → 10 min, 3 → 4 min. Multiply by
  `(1.5 − boredom/100)` and by `(1 + fatigue/100)`. Next time = `now + rng.expo(mean)`.
* Honeymoon: no pranks for `honeymoonMin` after boot (the robot is sweet first, that is the joke).
  A boot caused by the deep-sleep timer (`Brain::begin(now, true)`) has no honeymoon.
* Quiet hours (`quietFrom..quietTo`, local time, only when `timeValid()`): pranks with
  `makesNoise()` are skipped, Scheming plays no `Hehe`, the idle layer plays no `Sigh` and a
  held robot does not beep. Without valid time, quiet hours are off.
* `filmMode` ignores honeymoon, quiet hours and cooldowns, and shortens waits inside pranks.
* Only when `ownerHere` unless `needsOwner()` is false. `ownerHere` = radar present, or (radar
  missing) touched / heard within the last 5 min.
* Selection: weight = `score(ctx) × (0.2 + learned)` over allowed pranks; roulette wheel.
  Allowed = toxicity ≥ minToxicity, requirements met, cooldown elapsed, not the same prank twice
  in a row unless it is the only one.

### 6.4 Learning (bandit)

After `start()`, watch for `reactionWindowMs()`. Reaction events: any Touch*, Shake, Lifted,
Loud, Clap, OwnerLeaningIn, FakeButton, Bumped. Then
`learned += 0.15 × (reacted ? 1 : 0 − learned)`; `runs++`, `reactions++` if reacted; persist
`learned` under the prank name and `<name>_n` (runs) in the store. Also the mood updates above.

Not a reaction: Clap / Loud / Talking while the robot itself plays a sound or drives and 0.8 s
after (0.3 s after a servo gesture), and OwnerLeaningIn once a wheels prank has driven (the
ToF then sees the mug, not the owner).

### 6.5 Reflexes (pre-empt a prank via `abort()`; the safety layer pre-empts everything)

Background pranks (`Prank::background()` is true: `smoke_det`, `near_rhythm`, `fake_notif`,
`echo`, `mimic`, and `dodge` while it is not driving) only wait. Light reflexes
(petting, nose, back, shout, arrival, lean-in, bump, charger) and the idle fidgets run on top of
them and the prank keeps running; after such a reflex the face returns to Neutral. Every other
prank is exclusive: light reflexes are ignored while it runs. Shake, FreeFall, Lifted and
Flipped pre-empt every prank.

| Event | Response |
|---|---|
| TouchHead (short) | Neutral→Pleased for 1 s, then back. Every 3rd pet in a row: Suspicious side-eye. |
| TouchHeadLong | Annoyed: `LookAway`, ears back, `Snort`. If grudge > 50: `Bite` + `Growl` instead. |
| TouchBack | `Shiver`, then `TailFlick` ("get off"). |
| TouchNose | `Snort` + `HeadShake`, Surprised 600 ms. |
| Shake | Dizzy 3 s, then Offended state (grudge +20). |
| FreeFall | **Immediately** `Scream` (buzzer starts within one tick, wav follows), Scared, motors off, `flash`. |
| Landed | Dead expression, `SadTrombone` after 1 s, state Dead until any touch or 60 s. Then Dizzy → Neutral. |
| Lifted | Held: Angry, `Wiggle` maneuver (wheels spin in the air, only with wheels enabled; never in Lite), protest beeps every 2 s for at most 30 s, none in quiet hours. |
| PutDown | Offended 30–60 s (grudge +10), `LookAway`. |
| Flipped | `Flail`, panic `Alarm` beeps, Scared. |
| Upright | Dizzy 2 s, `HeadShake`. |
| Loud (shouting) | Smug, `Hehe`, boldness up; counts as a reaction. In Offended: ears back, ignores. |
| Clap | Echo: repeat with a `Beep` pair if echo prank is armed; otherwise a glance. |
| Talking | occasional `Yap` gesture + `BlaBla` if the `mimic` prank is armed. |
| OwnerArrived | `LookAway` + Smug for 3 s, then Neutral (демонстративно отворачивается). |
| OwnerLeft | Bored; sleep timer starts. |
| OwnerLeaningIn | Innocent expression (playing nice) unless in `play_dead`. |
| FakeButton | starts the `no_off` prank immediately (bypasses scheduling). |
| BatteryLow | LowBattery state. BatteryCritical → `Yawn`, `Nap`, deep sleep request 10 s later (6.10). Both are ignored when no battery is sensed. |
| ChargerConnected | Pleased 2 s, `Purr`. Cancels a pending goodbye. |

### 6.6 Idle layer

Blink every 2–6 s. Every 5–20 s one of: glance somewhere (`lookAt`), `Squirm`, `EarsPerk`,
`TailWag` once, `Sigh` (rare, not in quiet hours), look at the owner then away. Head "breathing" ±2° is done inside
the motion task when idle. Sleepy face when boredom > 85 and nothing happens; Sleep after the
owner is gone.

### 6.7 Pranks (`src/pranks/`), name → behaviour

17 pranks on the Full robot, 14 on Lite: `cat_mug`, `edge_peek` and `sneak` need the chassis
and are compiled only with `HAS_WHEELS`; `dodge` and `phone_vib` branch on `HAS_WHEELS` inside
one class (their `needsWheels()` returns `HAS_WHEELS`). `gift` belongs to the New Year pack and
scores 0 unless `Settings::packNewYear` is on.

| name | title (RU) | needs | behaviour |
|---|---|---|---|
| `cat_mug` | Кот и кружка | wheels, ToF | `GoToEdge` → `AlignEdgeRight` → `FollowEdge` until ObjectAhead (timeout 25 s → fail, Snort, `Backward`). Then: `LookAtOwner`, Scheming, pause 1–2 s, `PawWindup`, glance again, `PawSwipe`, check ToF: object gone → Evil + `EvilLaugh` + `TailWag`; still there → `Snort`, Offended, `Backward 5`. minToxicity 2, cooldown 40 min, fatigue +25. |
| `smoke_det` | Датчик дыма | — | One `SmokeDetector` chirp every 60–180 s for 10–25 min, screen Neutral as if nothing happens. Pauses while the owner leans in (radar distance at least 30 cm under the distance they were sitting at when the prank started, or within `OWNER_NEAR_CM` if they started farther than 150 cm or were absent) or a hand is in front of the ToF; resumes 90 s after they sit back. An owner who stays close for 2 min is treated as the new baseline. |
| `near_rhythm` | Почти ритм | — | `Beep` exactly every 60 s ten times, then skips the 11th; then one more 20–40 s later. |
| `phone_vib` | Телефон жужжит | wheels (Full) | 2–3 bursts of 300–600 ms, expression Innocent. Full: `Wiggle`. Lite: head ±0.06 and ears ±0.12 flipping every `PHONE_VIB_JITTER_MS` over a `PHONE_VIB_BUZZ_HZ` buzzer tone of the burst length. |
| `play_dead` | Мёртвый | ToF | Screen off, servos relaxed, no reactions for up to 8 min. When ToF < `TOF_LEAN_IN_MM` (owner leaning in): `flash`, `Scream`, Evil, `Bite`, then `EvilLaugh`. Touch also triggers it. |
| `edge_peek` | На краю | wheels | `EdgePeek`: nose over the edge, stare at the owner (LookAtOwner, Suspicious) for 10–20 s, `Backward 4`, Smug. |
| `stare` | Пялится | — | `LookAtOwner`, Neutral, no blinking for 40–90 s; then `LookAway` + `Sigh`. |
| `dodge` | Уворачивается | ToF, wheels (Full) | Armed for 3–5 min: when ToF < `TOF_HAND_MM` and falling → Mocking face, `Raspberry`, `TailFlick`, and the body gets out of the way: Full `Dodge` maneuver; Lite the head snaps 0.9 away from the owner's side in 120 ms with the ears flat, back in 500 ms. Up to 5 dodges. |
| `echo` | Эхо | — | Armed for 5 min: each Clap → after 400 ms the same number of `Beep`s; each Loud → `BlaBla`. A clap is a peak above `MIC_CLAP_THRESHOLD` that comes out of a quiet room and is over within 150 ms (a shout crosses the threshold too, but stays loud). Nothing moves and nothing sounds while the claps are counted: the robot's own noise mutes the microphone and would swallow the next clap. |
| `mimic` | Передразнивает | — | Armed for 5 min: while Talking → `Yap` gesture + `BlaBla`, Mocking face; stops when silent. One episode lasts at most 8 s, at most 8 episodes. While the robot's own voice or jaw runs and 1.2 s after (microphone mute tail + the hold time of the talk detector) a low `talking` flag says nothing about the owner: the face stays, no "they stopped" verdict, no repeat. |
| `fake_notif` | Уведомление | — | When the owner is present, still and the room is quiet: one `Notification`, Innocent face. Repeat 2–4 times over 10 min. |
| `sneak` | Переехал | wheels | needsOwner false, only when the owner is **absent** ≥ 2 min: `Wander` 15–40 s with cliff safety, then `TurnToHeading(owner)` and freeze Innocent. cooldown 2 h. |
| `clock` | Ложная тревога | — | needsOwner within `OWNER_FAR_CM`. Wait 10–60 s (film 1 s), `LookAtOwner` + Scheming 1.2 s, then `showText` of `CLOCK_COUNT_FROM`..0 once per `CLOCK_TICK_MS` with a `Tick` each (the face draws 1–2 digit captions huge, over the eyes), 2.5 s of nothing at zero, caption cleared, Innocent + `EarsUp` 3 s, Neutral. cooldown 30 min. |
| `whisper` | Шепчет | — | background. Quiet room only (`talking` false, envelope under `MIC_TALK_THRESHOLD`). `setVolume(WHISPER_VOLUME)` for the run; `BlaBla` with the jaw still every 6–15 s (film 1.5 s), `WHISPER_MUMBLES_MIN..MAX` times within 2–5 min. Owner leaning in (ToF < `TOF_LEAN_IN_MM`), any touch or radar under `OWNER_NEAR_CM`/2 → `audio.stop()`, Innocent, `EarsUp` 3.5 s. Volume restored at the end and in `abort()`. cooldown 40 min. |
| `judge` | Осуждает | — | background. Arms for 3–6 min (film 30 s) and accumulates `talking`; a pause over `JUDGE_SILENCE_RESET_MS` resets the count. At `JUDGE_TALK_MS` (film `JUDGE_TALK_FILM_MS`): `head(ownerSide, 1800)`, Suspicious, `EarsBack`, hold 4–8 s, `Sigh` (not in quiet hours), `LookAway`, Bored, Neutral. cooldown 30 min. |
| `gift` | Без подарков | New Year pack | score 0 without `cfg.packNewYear`. Pleased + `LookAtOwner`, caption from `IComms::secondsToNewYear()` ("до Нового года N дн." / "N ч." / "сегодня!", none without a valid clock) for `GIFT_CAPTION_MS`; Neutral 20–90 s (film 2 s); `Jingle`, Evil, caption "подарков не будет", `TailWag` 3.5 s; once or twice. cooldown 30 min. |
| `no_off` | Не выключается | — | Only via FakeButton. Presses within 300 ms of the start are ignored (the press that started it is not counted twice). Sequence: Innocent "ты серьёзно?" (showText), `HeadShake`; second press: screen off, 2 s, screen on Smug + `Hehe`; third press: "fake off" — screen off, relaxed, 40 s later one `Beep` and Evil grin, then Neutral as if nothing happened. |

Every prank: state machine on `Timer`s, `update()` returns false when done, `abort()` restores
the body (`stop()`, `PawRetract`, screen on, `Neutral`). `score()` returns 0 when it cannot run
and otherwise 0.5–2.0 scaled by mood: boredom favours loud ones, grudge favours `cat_mug`,
`play_dead`; high fatigue lowers wheel pranks.

### 6.8 Sounds

Buzzer patterns for every `Sound` (table in `audio.cpp`), wav for the ones marked wav-backed in
`types.h`. `tools/gen_sounds.py` generates all wavs synthetically (sine/FM/noise envelopes,
16 kHz mono 16-bit) so the repo works without recordings; users can drop in their own.

### 6.9 Face

Two eyes (rounded rectangles, 40×44 px at rest), brows, pupils with highlight, optional mouth
line for Evil/Sad/Mocking/Pleased. Palette: near-black background, eye colour cyan-white, pupil
black, brows dark grey; Angry/Evil shift the eye colour to red-orange, Dead to grey. Every
`Expression` in `types.h` must have a distinct look; `Dizzy` draws spirals, `Dead` draws X X,
`Mocking` rolls one eye up and draws a tongue. Transitions ease in-out. Blink = lids close and
open over ~120 ms.

### 6.10 Battery, deep sleep and wake

* A reading below `VBAT_ABSENT` (2.5 V) means no battery on the divider (USB only, switch off,
  divider not wired). The snapshot then carries `vbat` 0, there is no low or critical reaction
  and no deep sleep.
* Charger: a TP4056 never lifts the cell above 4.20 V. The charger is recognised by the voltage
  rising 40 mV within 2 min while the wheels are idle, or by a level above `VBAT_CHARGING`
  (4.18 V). Constants at the top of `hal/battery.cpp`.
* Critical battery: goodbye (Sleepy, `Nap`, `Yawn`), deep sleep request 10 s
  later, wake timer `DEEP_SLEEP_WAKE_CRITICAL_MS` (60 min). A charger within those 10 s cancels
  it. The goodbye is said once per discharge (store key `crit_said`, cleared when charging or
  above `VBAT_LOW` + 0.15 V).
* Owner away: Sleep after `sleepAfterMin`, deep sleep `deepSleepAfterMin` after the owner left,
  wake timer `DEEP_SLEEP_WAKE_MS` (10 min).
* Wake by the head pad or power-on: a normal boot with chirp, neutral pose, Wi-Fi, honeymoon.
* Wake by the timer: `main.cpp` runs a silent probe before anything else starts (no sound, no
  servo, no Wi-Fi, screen untouched). Battery still under `VBAT_CRITICAL` + 0.10 V and no
  charger → back to sleep for 60 min. Otherwise it listens to the radar for
  `DEEP_SLEEP_PROBE_RADAR_MS`: a person in `DEEP_SLEEP_PROBE_HITS` frames in a row → normal boot
  without the chirp and without honeymoon; nobody, or no radar → back to sleep for 10 min.
  Without a radar only the head pad wakes the robot from deep sleep.
* The wake threshold of the head pad uses the touch percentage from the settings.

### 6.11 Wheel safety (motion task)

In this order, every 20 ms:

1. Wheels switched off in the settings (`setWheelsEnabled(false)`) or a firmware update running
   (`setInhibit`): no duty, every maneuver refused, `Wiggle` included.
2. Snapshot older than `CLIFF_SNAPSHOT_MAX_AGE_MS` (60 ms): wheels stop, the maneuver fails.
   `Wiggle` is exempt (no net travel).
3. Lifted, flipped or falling: wheels stop (`Wiggle` exempt).
4. Cliff guard: no forward component over a front void, no reverse over a rear void. A spin
   with the rear over the void first creeps forward until the rear sees the desk; if the front
   is void or blocked too, the maneuver fails.

A safety stop out of a movement brakes the motors (both inputs high) for `CLIFF_BRAKE_MS`, then
releases them. An edge sensor whose calibration was rejected (baseline above 3000) reports an
edge, so the wheels stay blocked in that direction. Cliff and touch calibration are refused
while the wheels turn. Maneuver parameters are clamped (Forward/Backward 0..100 cm, Turn ±720°,
Wander ≤ 120 s, Wiggle ≤ 5000 ms), NaN and infinity are refused.

Sensor placement the guard relies on: FL and FR at least `CLIFF_SENSOR_LEAD_MM` (25 mm) ahead of
the wheel contact patch and `CLIFF_SENSOR_OUTBOARD_MM` (5 mm) outboard of the outer wheel face,
REAR at least 25 mm behind the caster contact point.

The self-test has one hook past rule 3: `MotionController::testWheels()` turns the wheels for at
most one second while the robot is lifted. Rules 1, 2 and 4 apply to it as to everything else.

In Lite (`HAS_WHEELS` 0) `wheelsLocked()` is always true: every maneuver is refused, `drive()`
reaches an inert `Motors`, and `setWheelsEnabled(true)` has no effect.

### 6.13 Lifted without edge sensors (Lite)

The Full robot reads "lifted" from the three cliff sensors (all see void, 6.11). Lite has none,
so `hal/sensors.cpp` reads it from the IMU alone (`IMU_LIFT_*` in `config.h`):

1. A candidate opens on a jolt: |g| deviates from 1 g by more than `IMU_LIFT_G` while the robot
   was still within the last 500 ms and the motors are off.
2. The lift is confirmed when the robot is still not "still" `IMU_LIFT_CONFIRM_MS` later, or
   tilts past `IMU_LIFT_TILT_DEG` in pitch or roll meanwhile (a hand is never level).
3. A candidate that is still again for `IMU_LIFT_CANCEL_MS` was a knock on the desk: dropped.
4. Put down: resting upright (`still` and az > 0.7) for `IMU_LIFT_PUTDOWN_MS`.

Known limits, documented for the owner: a robot carried perfectly level and smoothly reads as
standing; a robot held still in the air reads as put down after 0.8 s (the Full robot's edge
sensors would keep saying "lifted"). `SensorSnapshot::cliff[]` stays false in Lite,
`cliffFault()` is always false, `Ev::Cliff*` never fire.

### 6.12 Pause (`CmdId::Pause`)

`arg = 1` pauses the brain, `arg = 0` resumes it. Pausing aborts the running prank (its
`abort()` restores the body), cancels scheming and the reflex in progress, stops the wheels and
the sound, switches the screen on with a Neutral face, and sets the state to Idle with the idle
face off. While paused:

* `tick()` only stores the snapshot: no safety choreography, no reflexes, no pranks, no idle
  layer, no power layer (so no deep sleep request either);
* `onEvent()` logs the event (`[EV]`) and drops it; the mood is frozen;
* `ForcePrank` is refused (`reason=paused`), `Sleep` is ignored;
* `Say`, `Express`, `Gesture`, `Maneuver`, `FilmMode`, `ResetMood`, `ResetLearning` work: the
  pause exists so that the body can be driven by hand.

Resuming restarts the timers that would otherwise fire on stale time stamps, restores the
idle face and rolls a new wait for the next prank. `Telemetry::paused` carries the flag;
`main.cpp` publishes the telemetry at once when it flips. The wheel safety of the motion task
does not depend on the brain and stays on.

## 7. Web panel

Access: every route asks for HTTP digest authentication, user `troll`, password = the device
password (10 characters, generated at first boot, NVS `cfg`/`devpw`, printed in the serial log
at every boot, shown on the screen when the access point comes up and after a long press of the
button). The same password protects the `TROLL-xxxx` access point and ArduinoOTA. Every request
other than GET must carry the header `X-Troll: 1`. The access point starts by itself only
without saved credentials or when the network cannot be reached within 30 s after boot; a long
press of the button (`FakeButtonLong`) brings it up on request. `filmMode` is a session flag
and is never stored as on.

Single embedded HTML page (Russian UI, dark, mobile-first, no frameworks, plain fetch of the
JSON API, refresh every second). Sections: состояние (state, mood bars, current/next prank),
проказы (list with learned bar, runs, «Запустить» buttons, «Стоп»), режим съёмки (buttons for
every Expression, Gesture, Sound, Maneuver with param; drive pad), датчики (live snapshot),
настройки (toxicity, quiet hours, sound, wheels, the New Year pack toggle, Wi-Fi, hostname,
timezone, calibrate cliff/touch, reset heading, reset learning, reboot), обновление (firmware /
filesystem upload). The header shows the build variant (Lite / Full) from `/api/state`
`variant`; with `lite` the page hides every wheel control (`body.lite .wheels`): the wheels
checkbox, maneuvers, drive pad, cliff thresholds and calibration, the motor test and the cliff
sensor rows. `packNewYear` is a stored setting; `main.cpp` mirrors it into `Face::setHat()`.
The датчики tab also holds the самопроверка block: buttons for "everything", "motors", "one
module" and the table of results with Russian hints.

`GET /api/selftest?module=all|<name>[,<name>...][&force=1]` starts a run in the self-test task
and answers at once; `GET /api/selftest/result` returns the results so far and is polled while
`running` is true. Neither handler blocks the async_tcp task. `module=motors` moves the wheels,
so it also needs the `X-Troll` header although it is a GET.

## 8. Coding rules

* English identifiers and comments; Russian only in user-facing strings (panel, showText).
* `namespace troll` everywhere. One class per file, file name = header name.
* Use constants from `config.h`; add new ones there rather than inline.
* Logging with `log_i/log_w/log_e` (ESP) — never `Serial.print` in modules. Machine-readable
  lines go through `diag` (section 9); `hal/console.cpp` is the only file that touches `Serial`.
* Fail soft: a missing sensor logs once and reports "not ok"; the robot keeps running with the
  features that remain (no ToF → no `cat_mug`, no radar → owner presence by touch/sound).
* Pranks and core: no Arduino headers, no `millis()`, no `esp_random()`, no `delay()`. The brain
  logs through `IRobot::log` (a function pointer, null = silent), never through a header of the
  platform.

## 9. Diagnostics

Everything a person or a program needs to bring the robot up over the USB cable. User-facing
description: `docs/testing.md` / `docs/en/testing.md`.

### 9.1 Tagged log lines

One line each, `key=value` pairs, a fixed tag at the start. Free-form driver messages keep
using `log_i/log_w/log_e`.

| Tag | Source | Content |
|---|---|---|
| `[BOOT]` | `main.cpp`, end of `setup()` | fw version, build variant (`variant=full|lite`), reset reason, wake cause; modules found; heap, PSRAM, flash; settings without secrets; network. The radar verdict follows 3.5 s later from the console task. |
| `[EV]` | brain | `[EV] t=<ms> <EventName> arg=<n>` for every event the brain receives, `Tick1s` excepted; also while paused. Off after boot, `events on` switches it (the filter sits in `Diag::brainSink`). |
| `[BRAIN]` | brain | `state A -> B`; `prank start <name> forced=<0|1>`; `prank end <name> aborted=<0|1> reacted=<0|1> learned=<x>` (values at that moment); `learn <name> reacted=<0|1> learned=<x> runs=<n>` when the reaction window closes; `next prank in <s> s`; `prank refused <name> reason=unknown|paused|wheels_off|not_on_desk`; `paused`; `resumed`. |
| `[MOOD]` | brain, console | `bored=.. grudge=.. bold=.. fatigue=..` once a minute and on `mood`. |
| `[MAN]` | motion task | `<name> start param=<p>`; `<name> done`; `<name> failed reason=timeout|no_object|cliff|rear_void|blocked|turn_timeout|align|not_on_desk|stale_sensors|wheels_off|unknown_maneuver`; `<name> cancelled`. |
| `[SENS]` | console | one line with every field of `SensorSnapshot`, on `sensors` and per `sensors watch` period. |
| `[SELFTEST]` | self-test | see 9.3. |
| `[CAL]` | console | result of `cal cliff` / `cal touch`. |
| `[NET]` | console | `wifi up ip=.. rssi=.. host=..`, `wifi down`, `ap up name=.. ip=..`, `ap down`. |
| `[STATUS]` `[PRANK]` `[HELP]` | console | answers to `status`, `pranks`, `help`. |
| `[CON]` | console | `[CON] ok <command>` or `[CON] err <command> reason=<why>`: the last line of every answer. |

### 9.2 Serial console

115200 on the native USB port, one command per line, any line ending, not case sensitive:

```
help | status | mood | pranks
sensors | sensors watch <ms> | sensors stop
events on|off | brain on|off | film on|off
prank <name> | stop
say <sound> | face <expression> | gesture <name or number> | man <name or number> [param]
drive <l> <r> <ms> | servo <ch> <deg>
selftest | selftest <module> [<module> ...] | selftest motors [force]
cal cliff | cal touch | heading reset | reboot
```

`prank`, `stop`, `say`, `face`, `gesture`, `man`, `brain`, `film` are posted to the CommandBus
(`brain off` = `CmdId::Pause` 1). `drive`, `servo`, `cal`, `heading reset` use the same
thread-safe entry points as the web panel. `drive` is limited to 2 s and stays under the cliff
guard.

### 9.3 Self-test

```
[SELFTEST] START run=<n> modules=<mask> force=<0|1>
[SELFTEST] <module> PASS|FAIL|SKIP|CHECK <key=value ...> ; <hint>
[SELFTEST] <module> WAIT <key=value ...> ; <what the person should do now>
[SELFTEST] SUMMARY pass=.. fail=.. skip=.. check=.. [aborted=<why>]
```

PASS / FAIL: the firmware judged by itself. CHECK: a person has to look, listen or touch.
SKIP: the module is absent or the test does not apply; in Lite `cliff` and `motors` answer
`SKIP reason=lite` and `servos` swings only the channels `SRV_PRESENT()` admits. Modules, in this order: `board`, `fs`,
`power`, `i2c`, `imu`, `tof`, `cliff`, `touch`, `mic`, `radar`, `display`, `buzzer`, `speaker`,
`servos`, `motors`, `wifi`. `selftest` without arguments runs all of them except `motors`.

The run pauses the brain first (it waits up to `SELFTEST_PAUSE_WAIT_MS` for
`Telemetry::paused`) and resumes it at the end unless it was paused before. No run starts while
a firmware update is being written. `motors` runs only on an explicit request, and only while
the snapshot says `lifted` or the request carries `force`; on the desk the cliff guard stays in
charge. The results are kept in `SelfTest` for the web panel (section 7).
