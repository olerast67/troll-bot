# Troll Bot

A desk robot with one job: annoying its owner. It pushes things off the desk, beeps at random, plays dead, refuses to switch off, turns away when you pet it, and learns which of these gets to you the most. Everyone builds cute robots. This one is a cat in a robot body.

Built from cheap Aliexpress modules and whatever was in the drawer. The brain is an ESP32-S3 N16R8. The firmware is tested on me: I share a desk with it.

[Русская версия](README.md)

## What it does

The robot sits on the desk and waits. It knows where you sit. It keeps four moods (boredom, grudge, boldness, fatigue) that shift with whatever happens to it. When boredom is high and you are around, it picks a prank, takes a beat (squints, glances at you, snickers) and does the thing. Then it watches you for 20 seconds: touch, shake, lift, shout, clap, leaning in, poking the button. Any reaction makes that prank more likely next time. Silence makes it rarer. Weights and grudge survive a reboot.

For the first 15 minutes after power-up it is sweet. That is part of the joke.

| Prank | What it does | Needs | Toxicity |
|---|---|---|---|
| `cat_mug` | Drives to the desk edge, finds the mug, looks you in the eye and pushes it off with its paw | wheels, ToF | 2 |
| `smoke_det` | Chirps once every one to three minutes like a smoke detector with a dying battery, face perfectly innocent. Goes quiet when you come looking | | 1 |
| `near_rhythm` | Beeps exactly once a minute, ten times, skips the eleventh. You wait. Half a minute later it beeps | | 1 |
| `phone_vib` | Buzzes its wheels against the desk like a phone on vibrate | wheels | 1 |
| `play_dead` | Screen off, servos limp, for up to eight minutes. Lean in to check: flash, scream, bite, evil laugh | ToF (or touch) | 2 |
| `edge_peek` | Hangs its nose over the desk edge and stares at you suspiciously for a long time. Then backs off, smug | wheels | 1 |
| `stare` | Just stares. For a minute. Without blinking. Then looks away and sighs | | 1 |
| `dodge` | Reach for it: it jumps back and blows a raspberry. Up to five times | wheels, ToF | 1 |
| `echo` | Clap twice: half a second later it beeps twice. Shout: it goes bla-bla | mic | 1 |
| `mimic` | While you talk, its jaw flaps and it mumbles until you stop | mic | 1 |
| `fake_notif` | When the room is quiet and you sit still, a phone notification ding. Innocent face | | 1 |
| `sneak` | While you are away it drives somewhere else, turns back toward your chair and freezes | wheels | 2 |
| `capslock` | Over Bluetooth: toggles Caps Lock, turns the volume down, jiggles the mouse. One to three times in five minutes | pairing | 2 |
| `telegram` | Sends you a passive-aggressive Telegram message. Sometimes about how long you were gone | Telegram | 1 |
| `no_off` | Press the power button: "seriously?". Second press: goes dark for two seconds, comes back smirking. Third: goes dark, one beep and an evil grin 40 seconds later | button | |

On top of the pranks there are reflexes. Pet its head: pleased. Pet longer than three seconds: turns away and snorts, or bites if it holds a grudge. Touch its back: shivers and flicks its tail. Shake it: dizzy, then thirty to ninety seconds of sulking. Drop it: screams in mid-air, lies dead after landing until you touch it. Lift it: angry, spins its wheels in the air. Flip it: flails and sounds an alarm. Shout at it: smirks. You arrive: it pointedly looks away. You leave: it gets bored and falls asleep after 20 minutes.

## Hardware

Board: ESP32-S3-DevKitC-1 N16R8 (16 MB flash, 8 MB PSRAM). Every pin and threshold is in `src/config.h`.

Required:

| Module | Role |
|---|---|
| ESP32-S3-DevKitC-1 N16R8 | brain, Wi-Fi, Bluetooth, BOOT button as the fake power button |
| 128×128 SPI display, ST7735S 1.44" (or SSD1351 1.5" OLED via a build flag) | the face |
| MPU6050 | fall, shake, flip, lift, heading from the gyro |
| Passive buzzer + NPN transistor | beeps, smoke-detector chirp, fallback for every sound |
| Three copper-tape pads | touch: head, back, nose |
| 1S LiPo with protection, TP4056 charger, 5 V 3 A boost | power, see [hardware/WIRING.md](hardware/WIRING.md) |
| 100k/100k divider | battery monitoring |

Optional (the robot runs without them, it just loses some pranks):

| Module | What it adds | Without it |
|---|---|---|
| PCA9685 + 6 servos SG90/MG90S | head, paw, jaw, two ears, tail | only the face on the screen, no paw, no body language. Boring |
| 2× N20 motor + DRV8833 | wheels | no driving pranks; turn "wheels" off in settings |
| 3× TCRT5000 | desk edge under the front corners and at the rear, lift detection | mandatory if you have wheels |
| VL53L0X | object in front of the paw, an approaching hand, a face leaning in | no `cat_mug`, no `dodge`, `play_dead` scares by touch only |
| MAX4466 | claps, shouting, talking, silence in the room | no `echo`, no `mimic`, no reaction to shouting |
| MAX98357A + 4–8 Ω speaker | scream, laugh, sigh, fart and the other wavs | the same, on the buzzer |
| LD2410C radar | whether you are in the room and how far, even sitting still | presence from touch and sound in the last 5 minutes |

Wi-Fi and Bluetooth are on the board: web panel, time for quiet hours, Telegram, over-the-air updates, the keyboard.

## Wiring

In short: everything on I2C (pins 8/9) except the display (SPI 40/41/42/39/38), the motors (15–18), the buzzer (2), the speaker (I2S 13/14/48) and the radar (UART 21/47). Cliff sensors on ADC 4/5/6, mic on 7, battery on 1, touch pads on 10/11/12. The full table per module, the power scheme, mechanical notes and a first power-up checklist: [hardware/WIRING.md](hardware/WIRING.md).

Two rules I broke and regretted: the servos get their own 5 V rail with a 470–1000 µF capacitor, never the board's 5V pin; every module shares one ground.

## Build and flash

You need Python 3 and PlatformIO. The platform is pioarduino (Arduino-ESP32 3.x); libraries download on the first build.

```
pip install platformio
git clone <repository url> troll_bot
cd troll_bot
python tools/gen_sounds.py      # synthesises data/sounds/*.wav, they are not in the repo
pio run                         # build
pio run -t upload               # flash over USB
pio run -t uploadfs             # upload the sounds to LittleFS
pio device monitor              # log, 115200
```

Plug into the connector labelled USB (the native S3 port, the console lives there). If the board is not found during upload: hold BOOT, press RESET, release BOOT, run `upload` again.

You can replace the sounds with your own: 16 kHz, mono, 16-bit PCM, same file names in `data/sounds/`, then `uploadfs` again. A missing file falls back to the buzzer.

SSD1351 OLED instead of the TFT: in `platformio.ini` replace `-DTROLL_PANEL_ST7735=1` with `-DTROLL_PANEL_SSD1351=1`.

### First boot

1. Put the robot on the desk, facing you, and leave it alone for a second. It calibrates the gyro and samples what the desk looks like under the cliff sensors. Your direction becomes heading zero: whenever a prank says "turn to the owner", that is where it turns.
2. The robot brings up an access point `TROLL-xxxx` (xxxx: four characters from the board's MAC address). Password: `trolltroll`, set in `config.h` as `AP_PASSWORD`.
3. Open `http://192.168.4.1`, the settings tab, enter your Wi-Fi, save. From then on the robot is at `http://troll.local` (the name is changed in the same place).
4. Set toxicity, quiet hours, time zone, sound and wheels there as well.

Later updates over the air: `pio run -e esp32s3_ota -t upload`, or upload the firmware file in the update tab. Flash layout: two 4 MB firmware slots plus 7.9 MB for sounds.

## Web panel and film mode

One page, dark, phone-first, refreshes once a second.

- State: which mode it is in, four mood bars, what it is doing now, when the next prank is due.
- Pranks: the list with a "how much this annoys you" bar, run count, a "Run" button on each and "Stop".
- Film mode: a button for every expression, gesture, sound and maneuver, plus a drive pad. While it is on, the robot ignores the honeymoon, quiet hours and cooldowns, and cuts the long waits inside pranks to half a second. It exists for shooting videos and testing hardware without waiting half an hour.
- Sensors: live readings of everything connected. The first place to look when something is off.
- Settings: toxicity, quiet hours, sound, wheels, keyboard with an "Allow pairing 2 min" button, Telegram (token, chat id, "Test"), Wi-Fi, hostname, time zone, cliff and touch calibration, heading reset ("the owner is where I am facing"), reset learning, reboot.
- Update: firmware and filesystem upload from the browser.

The panel has no password. It is your home network; do not expose it to the internet.

## Toxicity and quiet hours

Toxicity is one dial, 0–3.

| Level | Mean interval between pranks | What is allowed |
|---|---|---|
| 0 | never | reflexes and the face only |
| 1 | 30 minutes | harmless: beeps, staring, echo, notification |
| 2 (default) | 10 minutes | plus the mug, play dead, sneaking, the keyboard |
| 3 | 4 minutes | the same, often |

The interval is not fixed: the actual wait is drawn from an exponential distribution around the mean, so you cannot get used to it. Boredom shortens it, fatigue after a big prank stretches it. It never does the same prank twice in a row.

Quiet hours: 23:00 to 08:00 local time by default (time zone in settings, time from NTP over Wi-Fi). Noisy pranks are skipped in that window; silent ones (staring, nose over the edge, sneaking, keyboard, Telegram) still run. Without a valid time there are no quiet hours.

Honeymoon: no pranks for the first 15 minutes after power-up. Long enough for the guest you are showing it to to say "how cute".

## How it learns

Every prank is an arm of a multi-armed bandit. It has a weight `learned` from 0 to 1, starting at 0.5. After a run the robot watches for a reaction (20 seconds normally, longer for the slow pranks). Reaction: `learned += 0.15 × (1 − learned)`. None: `learned −= 0.15 × learned`. When picking the next prank, each one's chance is its current desire (which depends on mood) times `0.2 + learned`, then a roulette wheel. The weight never reaches zero: even an unpopular prank gets retried now and then.

Weights, run counts and mood live in NVS, saved every five minutes and before sleep. "Reset learning" in the panel wipes them.

Mood matters too. Boredom grows while you are around and not touching it. Grudge grows with shakes, lifts, bumps and the fake button and decays at 0.02 per second, so it holds a grudge for a long time. Boldness rises when a prank worked and drops when it did not. Fatigue jumps after driving pranks, and it rests.

## Safety notes

Cliff sensors. The TCRT5000 is bad at glass and matte black surfaces. Calibration happens automatically at boot on whatever desk it stands on; move it to another desk and recalibrate from the panel. Do the first drives on a desk with a pillow on the floor and a hand ready. Not sure: turn the wheels off in settings, everything else keeps working.

Power. Servos and motors pull inrush current; on the board's 5V pin the voltage sags and the ESP reboots. A separate 3 A boost, a 470–1000 µF capacitor at the PCA9685 input, one common ground. LiPo only with a protection board; do not leave it charging unattended. The real switch hides on the bottom, the button on top is fake.

The paw. It really pushes things off. A mug of coffee next to a laptop is a bad idea. I tested with an empty mug over a carpet.

Bluetooth keyboard. The robot shows up as `Logitech K380` in the device list. Off by default. Pairing is manual only: a button in the panel opens a two-minute window, after that the robot accepts no new hosts. The firmware can only press Caps Lock, Scroll Lock, volume, mute and nudge the mouse by two pixels; it cannot type text by design, there are no other keys in the code. Still, do not enable it on a work computer with someone else's data.

Telegram. The bot token is stored in NVS in plain text. Make a separate bot for the robot.

The brain never blocks: if a module is missing, the robot logs it once and carries on without that part. No ToF: no mug. No radar: presence from touch and sound.

## Adding a prank

One file `src/pranks/<name>.cpp`, a class derived from `Prank`, a state machine on `Timer`, no `delay`, no Arduino, `abort()` puts the body back in order. Declare it in `pranks.h`, add a line to `registry.cpp` and a row to the table in `ARCHITECTURE.md`. Details with an example: [CONTRIBUTING.md](CONTRIBUTING.md).

## Layout

```
src/config.h        pins and constants
src/core/           brain and contracts, pure C++, builds on the PC for tests
src/pranks/         one file per prank
src/hal/            sensors, motors, servos, face, sound, sleep
src/web/            Wi-Fi, panel, OTA, Telegram, BLE keyboard
tools/gen_sounds.py sound synthesis
hardware/WIRING.md  wiring
ARCHITECTURE.md     how it all works, behaviour point by point
```

Brain and prank tests run on the computer without a board: `pio test -e native`.

## Licence

MIT, see [LICENSE](LICENSE). The sounds are synthesised by a script; there are no third-party recordings in the project. If the robot pushed your mug off, it is your mug.
