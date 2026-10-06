# Contributing to Troll Bot

Read `ARCHITECTURE.md` first. It is the contract every module is written against: threading (section 4), behaviour (section 6), coding rules (section 8). The headers under `src/core/` are the source of truth for signatures.

Most contributions are new pranks, so that is what this file is mostly about.

The firmware compiles but has not run on hardware yet. The first robot is being assembled. A report from a real build is as useful as code.

## Licence and name

| What | Licence |
|---|---|
| Firmware, tests, tools: `src/`, `test/`, `tools/` | [GPL-3.0](LICENSE) |
| Hardware designs: `hardware/` | [CERN-OHL-S-2.0](hardware/LICENSE) |
| Documentation: `README`, `docs/` | [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) |

Contributions are accepted under the same licences. By opening a pull request you agree that your code is published under GPL-3.0, your hardware designs under CERN-OHL-S-2.0 and your documentation under CC BY-SA 4.0. Send only work that you have the right to publish under these licences.

The name olerast, the name Troll Bot and the character of the robot are not covered by these licences. The rules for them are in [TRADEMARKS.md](TRADEMARKS.md). A fork that is sold or published as a separate product needs its own name.

## Where the documentation is

| Topic | Russian | English |
|---|---|---|
| Overview | [README.md](README.md) | [README.en.md](README.en.md) |
| Parts list | [docs/bom.md](docs/bom.md) | [docs/en/bom.md](docs/en/bom.md) |
| Wiring | [docs/wiring.md](docs/wiring.md) | [docs/en/wiring.md](docs/en/wiring.md) |
| Flashing | [docs/flashing.md](docs/flashing.md) | [docs/en/flashing.md](docs/en/flashing.md) |
| First power-up and calibration | [docs/first-boot.md](docs/first-boot.md) | [docs/en/first-boot.md](docs/en/first-boot.md) |
| Pranks and character | [docs/pranks.md](docs/pranks.md) | [docs/en/pranks.md](docs/en/pranks.md) |
| Web panel and JSON API | [docs/web-panel.md](docs/web-panel.md) | [docs/en/web-panel.md](docs/en/web-panel.md) |
| Troubleshooting | [docs/troubleshooting.md](docs/troubleshooting.md) | [docs/en/troubleshooting.md](docs/en/troubleshooting.md) |
| Firmware design | | [ARCHITECTURE.md](ARCHITECTURE.md) |

## Adding a prank

A prank is one class in one file under `src/pranks/`. It is pure C++, compiled both for the robot and for the host tests, and it is driven by the brain: `start()` once, then `update()` at 50 Hz until it returns `false`.

### 1. Pick a name

`name()` is the NVS key, the web API id and the log tag. Rules: snake_case, `[a-z0-9_]`, at most 12 characters. The limit comes from NVS: the brain stores `<name>` and `<name>_n` and a Preferences key is capped at 15 characters. The comment in `src/core/prank.h` mentions 15 characters, which is the NVS cap. With the `_n` suffix the working limit is 12. `title()` is Russian and goes to the web panel.

### 2. Declare the class in `src/pranks/pranks.h`

Every prank derives from `Prank` (`src/core/prank.h`). Override what differs from the defaults:

| Method | Default | Meaning |
|---|---|---|
| `minToxicity()` | 1 | 1 harmless, 2 real trolling, 3 only at full toxicity |
| `needsOwner()` | true | only when the owner is present; `sneak` sets it to false |
| `needsWheels()` | false | skipped when wheels are off in settings. A prank that cannot exist without the chassis is compiled only under `#if HAS_WHEELS` (see `cat_mug`); a prank that exists on both robots but moves differently branches on `HAS_WHEELS` inside and returns `HAS_WHEELS != 0` here (see `dodge`) |
| `makesNoise()` | true | blocked during quiet hours; set to false for silent pranks |
| `background()` | false | true for a prank that mostly waits and leaves the body free: light reflexes and idle fidgets keep running on top of it and the prank is not aborted by them |
| `cooldownMs()` | 15 min | minimum time between two runs |
| `reactionWindowMs()` | 20 s | how long the brain watches for a reaction after `start()`; make it longer than the prank itself for slow ones |

Keep the state in private members, and keep it small: an `enum class Step`, a few `Timer`s, a counter or two. Nothing is allowed to leak between runs, so `start()` must reset everything.

```cpp
// ---------------------------------------------------------------- yawn_loop
// Yawns at the owner three times in a row, then looks away. Because it can.
class YawnLoopPrank final : public Prank {
 public:
  const char* name() const override { return "yawn_loop"; }
  const char* title() const override { return "Зевает"; }
  uint32_t cooldownMs() const override { return 30u * 60u * 1000u; }
  float score(const Ctx& c) const override;
  void  start(Ctx& c) override;
  bool  update(Ctx& c) override;
  void  abort(Ctx& c) override;

 private:
  enum class Step : uint8_t { Look, Yawn, Gap, Away, Done };
  Step    step_ = Step::Done;
  Timer   t_;
  uint8_t yawns_ = 0;
};
```

### 3. Implement it in `src/pranks/<name>.cpp`

```cpp
#include "pranks/pranks.h"

namespace troll {

float YawnLoopPrank::score(const Ctx& c) const {
  if (!pu::basicOk(*this, c)) return 0;
  if (!c.s.still) return 0;                       // only while the robot sits quietly
  return pu::clampScore(1.0f * pu::boredomBoost(c.mood, 0.5f));
}

void YawnLoopPrank::start(Ctx& c) {
  yawns_ = 0;
  step_ = Step::Look;
  c.r.face.setIdle(false);
  c.r.motion.gesture(Gesture::LookAtOwner);
  c.r.face.lookAt(pu::ownerSide(c), 0);
  t_.set(c.now, pu::beat(c, pu::rangeMs(c, 800, 1500)));   // the beat before the payoff
}

bool YawnLoopPrank::update(Ctx& c) {
  switch (step_) {
    case Step::Look:
      if (!t_.due(c.now)) return true;
      step_ = Step::Yawn;
      c.r.face.setExpression(Expression::Sleepy, 300);
      c.r.audio.play(Sound::Yawn);
      c.r.motion.jaw(1.0f, 400);
      t_.set(c.now, pu::beat(c, 1500));
      return true;
    case Step::Yawn:
      if (!t_.due(c.now)) return true;
      c.r.motion.jaw(0.0f, 300);
      if (++yawns_ >= 3) {
        step_ = Step::Away;
        c.r.face.setExpression(Expression::Bored, 300);
        c.r.motion.gesture(Gesture::LookAway);
        t_.set(c.now, pu::beat(c, 1000));
      } else {
        step_ = Step::Gap;
        t_.set(c.now, pu::beat(c, pu::rangeMs(c, 1500, 3000)));
      }
      return true;
    case Step::Gap:
      if (!t_.due(c.now)) return true;
      step_ = Step::Yawn;
      c.r.face.setExpression(Expression::Sleepy, 300);
      c.r.audio.play(Sound::Yawn);
      c.r.motion.jaw(1.0f, 400);
      t_.set(c.now, pu::beat(c, 1500));
      return true;
    case Step::Away:
      if (!t_.due(c.now)) return true;
      c.r.face.setExpression(Expression::Neutral, 400);
      c.r.face.setIdle(true);
      step_ = Step::Done;
      return false;                                // done: the brain starts the reaction watch
    case Step::Done:
    default:
      return false;
  }
}

void YawnLoopPrank::abort(Ctx& c) {
  step_ = Step::Done;
  c.r.motion.stop();
  c.r.motion.jaw(0.0f, 150);
  c.r.face.setScreen(true);
  c.r.face.setExpression(Expression::Neutral, 250);
  c.r.face.setIdle(true);
}

}  // namespace troll
```

### 4. Register it

- `src/pranks/registry.cpp`: one static instance and one entry in `s_all[]`. The brain keeps raw pointers, so the objects live in static storage. A chassis-only prank goes inside the `#if HAS_WHEELS` blocks there and its count into `kPrankCount` in `test/test_pranks/test_pranks.cpp`.
- `ARCHITECTURE.md`, section 6.7: one row in the prank table (name, title, needs, behaviour, toxicity, cooldown).
- `README.md` and `README.en.md`: one row in the prank table.
- `docs/pranks.md` and `docs/en/pranks.md`: one row in the prank list and a step-by-step section.
- If the prank needs a new `Sound`: add it to the enum in `src/core/types.h` (wav-backed ones go after the buzzer-only block), to `soundName`/`soundFromName` in `src/core/names.cpp`, to the buzzer pattern table in `src/hal/audio.cpp` (every sound needs a buzzer fallback), and a generator in `tools/gen_sounds.py`.
- If it needs a new threshold: `src/config.h`, at the bottom, in a marked block. Prefer a file-local `constexpr` when nothing else will ever use it.

### The rules

These are enforced by review, and some by the host build, which has no Arduino at all.

- Pure C++. No Arduino headers, no `millis()`, no `esp_random()`, no `delay()`, no `Serial`, no FreeRTOS. Time is `c.now`; randomness is `c.rng` (`range`, `between`, `chance`, `expo`); the body is `c.r` (`IFace`, `IMotion`, `IAudio`, `IComms`, `IStore`, `IPower` in `src/core/robot_api.h`).
- Never block. `update()` runs at 50 Hz on the brain task together with reflexes and safety; it does one small step and returns. Waiting is a `Timer` and a `Step`, never a loop.
- No heap. No `new`, no `std::string`, no `std::vector`, no `String`. Fixed-size members only.
- No statics that carry state between runs. `start()` resets every member.
- `update()` returns `false` when done. From that moment the brain watches the reaction window, so leave the face and the body in a state where a reaction can happen (screen on, idle on).
- `abort()` restores the body: `c.r.motion.stop()`, paw retracted, screen on, `Neutral`, idle on, jaw closed. It is called when a reflex or the safety layer pre-empts you (a fall, a lift, a shake, a touch that matters more), and it must be safe to call in any `Step`.
- `score()` returns 0 when the prank cannot run now, otherwise 0.5-2.0 scaled by mood. Start with `pu::basicOk(*this, c)` and use `pu::boredomBoost`, `pu::grudgeBoost`, `pu::fatiguePenalty`, `pu::clampScore`. It is called every scheduling tick: no work in it.
- Every prank has a beat before the payoff: squint, glance at the owner, 0.5-1.5 s. Slow reads as a cat; fast reads as a machine.
- Film mode. Wrap pauses in `pu::beat(c, ms)` (capped at 0.5 s when filming) and long spans in `pu::span(c, normalMs, filmMs)`. The web panel is driving; nobody wants to wait eight minutes for `play_dead` on camera.
- Respect `c.quietHours` if you do anything noisy outside `makesNoise()`, and `c.cfg.wheelsEnabled` before touching the wheels.
- Mean, never dangerous. Nothing breaks and no real data is touched. A prank that deletes anything or drives off the desk on purpose will not be merged.
- Russian only in user-facing strings (`showText` captions in `src/pranks/strings_ru.h`). Identifiers, comments and log lines are English.

## Host tests

The brain and the pranks compile on the PC without any Arduino code. `platformio.ini` has two host environments that build `src/core/` and `src/pranks/` with `-DTROLL_NATIVE=1` and run Unity tests from `test/`: `native` is the Full robot, `native_lite` adds `-DTROLL_LITE=1`. Both must pass; the Lite build has no `CatMugPrank`, so tests of chassis pranks sit under `#if HAS_WHEELS`.

```
pio test -e native -e native_lite
pio test -e native -f test_brain      # one test folder: test_brain or test_pranks
pio test -e native_lite -v            # the Lite build, with output
```

You need a host C++17 compiler on the PATH: gcc or clang on Linux and macOS, MinGW-w64 (MSYS2) on Windows.

The real pranks are tested in `test/test_pranks/test_pranks.cpp` against a simulated body from `test/common/sim_robot.h`: maneuvers and gestures take simulated time, sounds keep the robot busy, the sensors follow a scripted timeline, and every body call lands in one trace that a test can check for order. A new prank gets its tests there: the happy path, every failure path, `abort()` at several points, film mode against normal mode. See [docs/en/testing.md](docs/en/testing.md).

The brain itself is tested in `test/test_brain/test_brain.cpp`. These tests build a mock `IRobot` that records every call (`setExpression`, `gesture`, `play`, `startManeuver`...) and answers `maneuverState()` / `gestureBusy()` as the test tells it to, a `Settings` with the values the test needs, and an `Rng` with a deterministic xorshift, and then drive the brain with `onEvent()` / `tick()` by hand, advancing `now` in 20 ms steps.

For a new prank, add a test that at least:

- runs it to completion with the mock reporting success and checks the calls that make the prank what it is (the paw swipe, the beep count, the caption);
- calls `abort()` in the middle of every `Step` and checks the body ends up stopped, screen on, `Neutral`;
- checks `score()` is 0 when a requirement is missing (owner absent, wheels off, quiet hours with `makesNoise()`);
- with `filmMode` on, finishes within a few seconds of simulated time.

Nothing in `src/hal/` or `src/web/` is testable on the host; those get tested on the robot, with the sensors tab and the serial log.

## Code style

- `namespace troll` everywhere. One class per file, file name equals header name.
- English identifiers and comments. Russian only in user-facing strings.
- 2-space indent, 100 columns, braces on the same line, `PascalCase` types, `camelCase` functions and variables, `member_` with a trailing underscore, `kConstant` for file-local `constexpr`, `UPPER_CASE` only for `config.h` macros.
- Constants from `config.h`; do not hard-code pins or thresholds in a module. New constants go at the bottom of `config.h` in a marked block, or stay file-local if nothing else needs them.
- Logging through `log_i` / `log_w` / `log_e`; never `Serial.print` in a module. A missing sensor logs once and reports "not ok"; the robot keeps running with what remains.
- Threading, from ARCHITECTURE section 4: a module that exposes methods to another task guards its shared state with a `portMUX_TYPE` critical section over tiny copies, or with a FreeRTOS queue. Never hold a critical section across I/O. Every task loop yields (`vTaskDelayUntil` or a queue wait). No dynamic allocation in the 50/100 Hz loops; big buffers go to PSRAM.
- Arduino-ESP32 3.x APIs only: `ledcAttach`/`ledcWrite`, `touchRead`, `analogReadMilliVolts`, `ESP_I2S.h`, `Preferences`, `LittleFS`. Not `ledcSetup`/`ledcAttachPin`, not `driver/i2s.h`.
- Complete code. No `TODO` stubs in a pull request.

## Pull requests

- One prank or one fix per pull request.
- Say what you ran it on: the board, which modules were connected, and what the robot actually did on the desk. "Compiles" is not a test for a prank.
- Do not commit `data/sounds/*.wav`; they are generated by `tools/gen_sounds.py` and git-ignored. A new sound means a new generator function, not a recording.
- Keep the docs in step: the tables in `ARCHITECTURE.md`, both READMEs and `docs/`. If a pin or a module changes, update `src/config.h`, `docs/wiring.md` and `docs/en/wiring.md` together.
- Every documentation change goes into both languages: `docs/` is Russian, `docs/en/` is English.
- Code stays under GPL-3.0 and hardware designs under CERN-OHL-S-2.0. Use the Troll Bot name and the character as [TRADEMARKS.md](TRADEMARKS.md) allows.
