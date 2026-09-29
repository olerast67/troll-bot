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
   a `toxicity` dial 0–3. The BLE keyboard can only press a whitelisted handful of keys.
7. **It learns.** Every prank is an arm of a multi-armed bandit. After a prank the robot watches
   20 s for a reaction (touch, shake, lift, shout, clap, owner leaning in, fake button). Reaction →
   that prank's `learned` weight goes up, silence → down. Weights persist.

## 2. Hardware

ESP32-S3-DevKitC-1 **N16R8** (16 MB flash, 8 MB octal PSRAM). All pins in `src/config.h`.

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
// NimBLE 2.x
NimBLEDevice::init(name); NimBLEServer* s = NimBLEDevice::createServer(); NimBLEHIDDevice hid(s);
NimBLECharacteristic* in = hid.getInputReport(1); in->setValue(buf, len); in->notify();
// LovyanGFX: a custom LGFX class deriving lgfx::LGFX_Device with lgfx::Bus_SPI + lgfx::Panel_ST7735S.
```

Compile-time switches: `TROLL_PANEL_ST7735` (default) / `TROLL_PANEL_SSD1351`; `TROLL_NATIVE`
is defined for the host build (core + pranks only).

## 4. Threading model

| Task | Core | Prio | Rate | Owns |
|---|---|---|---|---|
| sensors | 1 | 4 | 100 Hz | every sensor driver; publishes `SensorSnapshot`; posts `Ev` |
| motion | 1 | 3 | 50 Hz | servos easing, gestures, maneuvers, cliff safety, motors |
| brain | 1 | 2 | 50 Hz | `Brain::onEvent/tick/command`; publishes `Telemetry` |
| face | 1 | 1 | 30 fps | rendering |
| audio | 0 | 1 | event-driven | buzzer sequencer, wav streaming |
| comms | 0 | 1 | ~20 Hz | Wi-Fi manager, OTA, Telegram queue, NTP, connectivity events |
| async_tcp | 0 | — | — | web panel callbacks (library task) |

Rules:
* **The brain and the pranks never block.** No `delay`, no I/O, no `millis()` — they get `now`.
  They only call `IRobot` methods, which store a target or enqueue and return.
* Every module that exposes methods to another task guards its shared state with a
  `portMUX_TYPE` critical section (tiny copies) or a FreeRTOS queue. Never hold a critical
  section across I/O.
* `SensorHub::snapshot()` returns a copy; the sensor task writes `shared_` under `mux_`.
* Web callbacks run on the async_tcp task: they read `telemetryShare`, read `sensors.snapshot()`,
  and post to `commands`. They never touch `Brain` directly.
* Every task loop must yield (`vTaskDelayUntil` / queue wait) — the task watchdog is on.
* No dynamic allocation in the 50/100 Hz loops. Big buffers (sprite, wav chunk) go to PSRAM via
  `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)` or `ps_malloc`.
* Deep sleep is requested through `IPower`; `main.cpp` parks the body and calls `enterDeepSleep()`.

## 5. Module map and ownership

```
src/
  config.h                 pins, constants — shared, read-only for modules
  main.cpp                 wiring (written; modules must match its calls)
  core/                    PURE C++ (also compiled on the host)
    types.h robot_api.h prank.h brain.h        contracts (written)
    brain.cpp              layers, states, scheduling, learning, mood, telemetry
    names.cpp              soundName/soundFromName/stateName/expressionName
  pranks/                  PURE C++, one file per prank + registry.cpp
  hal/                     Arduino / ESP-IDF drivers
    event_bus.cpp  imu.cpp touch.cpp cliff.cpp mic.cpp battery.cpp tof.cpp radar.cpp sensors.cpp
    motors.cpp servos.cpp motion.cpp
    display_config.h face.cpp
    buzzer.cpp speaker.cpp audio.cpp
    power.cpp
  web/
    settings_store.cpp wifi_mgr.cpp ota.cpp telegram.cpp ble_hid.cpp comms.cpp
    panel.cpp panel_html.h (embedded page)   strings_ru.h (Telegram lines etc.)
test/test_brain/test_brain.cpp      host unit tests (Unity) with a mock IRobot
tools/gen_sounds.py                 synthesises data/sounds/*.wav (no numpy)
data/sounds/                        wav files (generated, git-ignored)
hardware/WIRING.md                  wiring table + power notes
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
sleepy face, complains, no pranks; critical → says goodbye, requests deep sleep.

### 6.2 Mood dynamics (per second)

* `boredom` +0.15/s while the owner is present and nobody touches the robot; +0.05/s when absent;
  −30 when a prank starts; −10 on any touch.
* `grudge` +20 shake, +15 lift, +10 put down roughly (bump), +5 fake button; −0.02/s decay;
  +5 when petting is interrupted... no: petting −2 per touch event (it is being nice, grudgingly).
* `boldness` +8 when a prank got a reaction, −5 when it did not; −3 when shouted at *during*
  Offended; drifts toward 50 at 0.01/s.
* `fatigue` +25 after a wheels prank, +10 after a sound prank; −0.1/s decay.
* All clamped 0..100. Saved to NVS every 5 min and on `save()`.

### 6.3 Scheduling

* Mean interval by toxicity: 0 → never, 1 → 30 min, 2 → 10 min, 3 → 4 min. Multiply by
  `(1.5 − boredom/100)` and by `(1 + fatigue/100)`. Next time = `now + rng.expo(mean)`.
* Honeymoon: no pranks for `honeymoonMin` after boot (the robot is sweet first, that is the joke).
* Quiet hours (`quietFrom..quietTo`, local time, only when `timeValid()`): pranks with
  `makesNoise()` are skipped. Without valid time, quiet hours are off.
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

### 6.5 Reflexes (pre-empt a prank via `abort()`; the safety layer pre-empts everything)

| Event | Response |
|---|---|
| TouchHead (short) | Neutral→Pleased for 1 s, then back. Every 3rd pet in a row: Suspicious side-eye. |
| TouchHeadLong | Annoyed: `LookAway`, ears back, `Snort`. If grudge > 50: `Bite` + `Growl` instead. |
| TouchBack | `Shiver`, then `TailFlick` ("get off"). |
| TouchNose | `Snort` + `HeadShake`, Surprised 600 ms. |
| Shake | Dizzy 3 s, then Offended state (grudge +20). |
| FreeFall | **Immediately** `Scream` (buzzer starts within one tick, wav follows), Scared, motors off, `flash`. |
| Landed | Dead expression, `SadTrombone` after 1 s, state Dead until any touch or 60 s. Then Dizzy → Neutral. |
| Lifted | Held: Angry, `Wiggle` maneuver (wheels spin in the air), protest beeps every 2 s. |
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
| BatteryLow | LowBattery state. BatteryCritical → Telegram "я умираю", `Yawn`, deep sleep request. |
| ChargerConnected | Pleased 2 s, `Purr`. |

### 6.6 Idle layer

Blink every 2–6 s. Every 5–20 s one of: glance somewhere (`lookAt`), `Squirm`, `EarsPerk`,
`TailWag` once, `Sigh` (rare), look at the owner then away. Head "breathing" ±2° is done inside
the motion task when idle. Sleepy face when boredom > 85 and nothing happens; Sleep after the
owner is gone.

### 6.7 Pranks (`src/pranks/`), name → behaviour

| name | title (RU) | needs | behaviour |
|---|---|---|---|
| `cat_mug` | Кот и кружка | wheels, ToF | `GoToEdge` → `AlignEdgeRight` → `FollowEdge` until ObjectAhead (timeout 25 s → fail, Snort, `Backward`). Then: `LookAtOwner`, Scheming, pause 1–2 s, `PawWindup`, glance again, `PawSwipe`, check ToF: object gone → Evil + `EvilLaugh` + `TailWag`; still there → `Snort`, Offended, `Backward 5`. minToxicity 2, cooldown 40 min, fatigue +25. |
| `smoke_det` | Датчик дыма | — | One `SmokeDetector` chirp every 60–180 s for 10–25 min, screen Neutral as if nothing happens. Pauses while the owner is within `OWNER_NEAR_CM`/ToF hand near, resumes 90 s after they sit back. |
| `near_rhythm` | Почти ритм | — | `Beep` exactly every 60 s ten times, then skips the 11th; then one more 20–40 s later. |
| `phone_vib` | Телефон вибрирует | wheels | `Wiggle` for 300–600 ms, 2–3 bursts, expression Innocent. |
| `play_dead` | Мёртвый | ToF | Screen off, servos relaxed, no reactions for up to 8 min. When ToF < `TOF_LEAN_IN_MM` (owner leaning in): `flash`, `Scream`, Evil, `Bite`, then `EvilLaugh`. Touch also triggers it. |
| `edge_peek` | На краю | wheels | `EdgePeek`: nose over the edge, stare at the owner (LookAtOwner, Suspicious) for 10–20 s, `Backward 4`, Smug. |
| `stare` | Пялится | — | `LookAtOwner`, Neutral, no blinking for 40–90 s; then `LookAway` + `Sigh`. |
| `dodge` | Уворачивается | wheels, ToF | Armed for 3–5 min: when ToF < `TOF_HAND_MM` and falling → `Dodge` maneuver, Mocking face, `Raspberry`. Up to 5 dodges. |
| `echo` | Эхо | — | Armed for 5 min: each Clap → after 400 ms the same number of `Beep`s; each Loud → `BlaBla`. |
| `mimic` | Передразнивает | — | Armed for 5 min: while Talking → `Yap` gesture + `BlaBla`, Mocking face; stops when silent. |
| `fake_notif` | Уведомление | — | When the owner is present, still and the room is quiet: one `Notification`, Innocent face. Repeat 2–4 times over 10 min. |
| `sneak` | Переехал | wheels | needsOwner false, only when the owner is **absent** ≥ 2 min: `Wander` 15–40 s with cliff safety, then `TurnToHeading(owner)` and freeze Innocent. cooldown 2 h. |
| `capslock` | Caps Lock | hid | `hidReady()`: 1–3 actions over 5 min from {CapsLockToggle, VolumeDown, MouseJiggle, ScrollLockToggle}, Innocent face throughout, `Hehe` after each, quietly. |
| `telegram` | Пишет в Telegram | telegram | One message from `strings_ru.h` (passive-aggressive, 30+ lines, some referencing mood/grudge/how long you were away). cooldown 3 h. |
| `no_off` | Не выключается | — | Only via FakeButton. Sequence: Innocent "ты серьёзно?" (showText), `HeadShake`; second press: screen off, 2 s, screen on Smug + `Hehe`; third press: "fake off" — screen off, relaxed, 40 s later one `Beep` and Evil grin, then Neutral as if nothing happened. |

Every prank: state machine on `Timer`s, `update()` returns false when done, `abort()` restores
the body (`stop()`, `PawRetract`, screen on, `Neutral`). `score()` returns 0 when it cannot run
and otherwise 0.5–2.0 scaled by mood: boredom favours loud ones, grudge favours `cat_mug`,
`play_dead`, `capslock`; high fatigue lowers wheel pranks.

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

## 7. Web panel

Single embedded HTML page (Russian UI, dark, mobile-first, no frameworks, plain fetch of the
JSON API, refresh every second). Sections: состояние (state, mood bars, current/next prank),
проказы (list with learned bar, runs, «Запустить» buttons, «Стоп»), режим съёмки (buttons for
every Expression, Gesture, Sound, Maneuver with param; drive pad), датчики (live snapshot),
настройки (toxicity, quiet hours, sound, wheels, HID + «Разрешить сопряжение 2 мин», Telegram
token/chat + «Тест», Wi-Fi, hostname, timezone, calibrate cliff/touch, reset heading, reset
learning, reboot), обновление (firmware / filesystem upload).

## 8. Coding rules

* English identifiers and comments; Russian only in user-facing strings (panel, Telegram, showText).
* `namespace troll` everywhere. One class per file, file name = header name.
* Use constants from `config.h`; add new ones there rather than inline.
* Logging with `log_i/log_w/log_e` (ESP) — never `Serial.print` in modules.
* Fail soft: a missing sensor logs once and reports "not ok"; the robot keeps running with the
  features that remain (no ToF → no `cat_mug`, no radar → owner presence by touch/sound).
* Pranks and core: no Arduino headers, no `millis()`, no `esp_random()`, no `delay()`.
