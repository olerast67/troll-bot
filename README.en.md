# Troll Bot

[Русская версия](README.md)

Troll Bot is a desk robot that annoys its owner. It pushes things off the desk, beeps at random times, plays dead, refuses to switch off, turns away when petted, and remembers which prank gets a reaction more often. The robot is built from ready-made modules around an ESP32-S3 board. The firmware is written in C++ for PlatformIO. Project author: olerast.

![ESP32-S3](https://img.shields.io/badge/platform-ESP32--S3-blue) ![PlatformIO](https://img.shields.io/badge/build-PlatformIO-orange) [![GPL-3.0](https://img.shields.io/badge/firmware-GPL--3.0-green)](LICENSE) [![CERN-OHL-S-2.0](https://img.shields.io/badge/hardware-CERN--OHL--S--2.0-green)](hardware/LICENSE)

![Robot concept: pushing a mug off the desk edge](docs/images/concept.jpg)

The picture is AI-generated from the description in the firmware, the robot itself is not built yet. The enclosure will differ: it comes after the breadboard build.

## Status

| Part of the project | State |
|---|---|
| Firmware | Written and compiles. Version 0.1.0. Two builds from one code base: Full and Lite. |
| First robot | Being assembled. The Lite version gets onto the desk first. |
| Testing on hardware | Not done yet. |
| Board schematic and enclosure models | Not published. |

Nothing in the repository has been tested on an assembled robot yet. When you build one, expect to tune the sensor thresholds and the servo limits. What to change and where is described in [docs/en/first-boot.md](docs/en/first-boot.md).

## Two versions

The robot comes in two versions on the same board with the same firmware. The version is chosen when the firmware is built: environment `esp32s3_full` or `esp32s3_lite` in `platformio.ini`. The pranks, the brain and the panel are shared; the differences are set by the flags `HAS_WHEELS`, `HAS_CLIFF`, `HAS_PAW`, `HAS_JAW`, `HAS_TAIL` in `src/config.h`.

| | Lite | Full |
|---|---|---|
| Hardware | ESP32-S3, 128x128 screen, MPU6050, buzzer, speaker, three touch pads, radar, rangefinder, PCA9685 and three servos: head and two ears. | The same plus paw, jaw, tail, two N20 motors with a DRV8833 driver and three cliff sensors. |
| Pranks | 14. `cat_mug`, `edge_peek` and `sneak` are missing from the list. `dodge` and `phone_vib` use the head and the ears. | 17, everything in the list below. |
| How it knows it was lifted | From the MPU6050: a jolt of acceleration after which the robot keeps moving or is tilted. A robot held level and still reads as put down after 0.8 seconds. | From the three cliff sensors: all three see a void. |
| Self-test | The `cliff` and `motors` items answer `SKIP reason=lite`. | All 16 items. |
| Panel | A Lite badge in the header. No wheels checkbox, drive pad, maneuvers or cliff thresholds. | A Full badge in the header. |
| Who it is for | A gift: it sits on a shelf or a desk, does not drive and drops nothing, but stares, whispers, judges and plays dead. | A robot that drives along the desk and pushes a mug off. Needs a desk with an edge and sensor calibration. |

Both versions know the New Year pack: the checkbox «Новогодний набор» (New Year pack) in the settings turns on a hat over the eyes, sleigh bells and the `gift` prank.

## What it does

The robot stands on the desk and watches the owner. It has four mood scales: boredom, grudge, boldness and fatigue. When the time comes, it picks a prank, looks at the owner with a squint for 1-3 seconds and performs it. There are no pranks in the first 15 minutes after power-on.

| Prank | What happens | What it needs |
|---|---|---|
| `cat_mug` | Drives to the desk edge, finds a mug, looks at the owner and pushes the mug off with its paw. | Wheels, cliff sensors, rangefinder, paw |
| `smoke_det` | Every 1-3 minutes makes the short chirp of a smoke detector. Goes silent when the owner comes close. | Buzzer |
| `near_rhythm` | Beeps once a minute ten times, skips the eleventh beep, and beeps once more half a minute later. | Buzzer |
| `phone_vib` | Imitates a phone on vibrate: Full jerks its wheels, Lite shivers its head and ears over a low buzzer hum. | Wheels, or head and ears |
| `play_dead` | Goes dark and limp for up to 8 minutes. When the owner leans in, it fires a flash, a scream and a laugh. | Rangefinder or touch pads |
| `edge_peek` | Hangs its nose over the desk edge and looks at the owner suspiciously for 10-20 seconds. | Wheels, cliff sensors |
| `stare` | Looks at the owner for 40-90 seconds without blinking. Then turns away and sighs. | Head servo |
| `dodge` | Dodges a reaching hand and mocks. Up to five times per prank. Full backs away on its wheels, Lite jerks its head away and flattens its ears. | Rangefinder, wheels or head |
| `echo` | Answers claps with the same number of beeps, and answers a shout with "bla-bla". | Microphone |
| `mimic` | While the owner speaks, flaps its jaw and mumbles. | Microphone, jaw |
| `fake_notif` | Plays a phone notification sound in silence. | Speaker or buzzer |
| `sneak` | While the owner is away, moves to another place, turns to the owner's chair and freezes. | Wheels, cliff sensors |
| `no_off` | Refuses to switch off from the fake button in three different ways. | BOOT button |
| `clock` | At a random moment shows a full-screen countdown from 10 to 0 with ticking. At zero nothing happens, the face is innocent. | Screen, buzzer |
| `whisper` | Mumbles barely audibly in a quiet room. Goes silent the moment the owner leans in or touches the robot. 3 to 5 times. | Speaker, rangefinder or touch pads |
| `judge` | When the owner has been talking for more than 20 seconds, turns its head to them slowly, looks suspicious, sighs long and looks away. | Microphone, head servo |
| `gift` | Only with the New Year pack. Shows how many days are left until New Year, then announces to sleigh bells that there will be no presents. | Clock over Wi-Fi, speaker |

The face is drawn on a 128x128 screen and has 18 expressions. Twelve of them are on the sheet below.

![Face expressions](docs/images/faces.jpg)

The sheet is AI-generated from the list of expressions in the firmware. On the real screen the eyes are drawn by code and look simpler.

Besides pranks there are reflexes: the robot answers petting, shaking, lifting, a fall, a flip, a shout and a clap. The pranks step by step and the reflex table are in [docs/en/pranks.md](docs/en/pranks.md).

## How it learns

Each prank has a weight from 0 to 1. At the start it is 0.5. From the start of a prank the robot watches the owner. The watch time depends on the prank and lasts from 20 seconds to 30 minutes. A touch, a shake, a lift, a bump, a shout, a clap, leaning towards the robot and a press of the fake button count as a reaction. After a reaction the weight grows, without one it falls. The chance of a prank at the next choice is proportional to its weight and to the mood of the robot.

The weights, the run counters and the mood are stored in the memory of the robot and survive a restart.

## What you need to build it

The full list with quantities and buying advice is in [docs/en/bom.md](docs/en/bom.md).

| Group | Contents |
|---|---|
| Required | ESP32-S3-DevKitC-1 N16R8 board, 1.44 inch ST7735S 128x128 display, MPU6050 sensor, passive buzzer with a transistor, copper tape for three touch pads. |
| Power | LiPo 1S battery with protection, TP4056 charger module, 5 V 3 A boost converter, 470-1000 uF capacitor, Schottky diode, switch. |
| Servos | PCA9685 board and SG90 or MG90S servos: six in Full, three in Lite. |
| Drive train | Full only: two N20 motors, DRV8833 driver, three TCRT5000 cliff sensors. |
| Sensors | VL53L0X rangefinder, MAX4466 microphone, LD2410C radar. |
| Sound | MAX98357A amplifier and a speaker. |

Without the modules from the last four rows the robot works but loses some of the pranks. Which modules go into Lite and into Full is listed in [docs/en/bom.md](docs/en/bom.md). There are no enclosure models in the repository yet.

## Quick start

1. Buy the modules from the list in [docs/en/bom.md](docs/en/bom.md).
2. Install Python and PlatformIO, and download the code into a short path like `C:\troll_bot`. The steps for Windows are in [docs/en/flashing.md](docs/en/flashing.md).
3. Flash the board before you assemble the robot. Type the commands in PowerShell or cmd.

   ```
   pip install platformio
   git clone https://github.com/olerast67/troll-bot.git C:\troll_bot
   cd C:\troll_bot
   python tools/gen_sounds.py
   pio run -e esp32s3_full -t upload
   pio run -e esp32s3_full -t uploadfs
   pio device monitor
   ```

   For the Lite version replace `esp32s3_full` with `esp32s3_lite` in both commands.

4. Connect the modules one at a time in the order from [docs/en/first-boot.md](docs/en/first-boot.md). The connection tables are in [docs/en/wiring.md](docs/en/wiring.md). The wheels are connected last; Lite has none. After every module type `selftest` in the serial monitor: it tests the modules and says which wire to check. The commands are described in [docs/en/testing.md](docs/en/testing.md).
5. Connect to the Wi-Fi network `TROLL-xxxx` and open `http://192.168.4.1`. The robot shows the network password on its screen and prints it in the log in the line `settings: device password`. The panel login is `troll`, the password is the same. Enter your home network in the settings.
6. Calibrate the touch pads and check the servos. On Full also calibrate the cliff sensors and check the direction of the motors.
7. Choose the toxicity level and the quiet hours.
8. Put the robot on the desk facing you and switch it on. It behaves well for the first 15 minutes.

If something goes wrong, open [docs/en/troubleshooting.md](docs/en/troubleshooting.md).

## Safety

1. The paw pushes objects off the desk. Do not put dishes with liquid or fragile things next to the robot.
2. Do the first drives with a pillow on the floor by the desk and keep your hand close. The cliff sensors see black matte and glass desks poorly.
3. The servos and motors are powered from a separate 5 V rail. Do not power them from the 5V pin of the board.
4. The LiPo battery must have a protection board. Do not leave it charging unattended.
5. The web panel, the access point and the update over Wi-Fi are protected by the device password. The connection is not encrypted. Connect the robot only to a home network.

## Web panel and film mode

The robot serves one control page at `http://troll.local`. It has six tabs: state, pranks, filming, sensors, settings, update. The panel is in Russian.

Film mode is for videos and for checking the hardware. In it the honeymoon, the quiet hours and the cooldowns between pranks do not apply, and the pauses inside pranks are cut to 0.5 seconds. Each face, gesture, sound and maneuver is started with its own button.

The tabs and the JSON API table are described in [docs/en/web-panel.md](docs/en/web-panel.md).

## Documentation

| File | What is in it |
|---|---|
| [docs/en/bom.md](docs/en/bom.md) | What to buy: modules, power, consumables, tools. |
| [docs/en/wiring.md](docs/en/wiring.md) | How to wire it: power scheme, buses, pin tables, placement in the enclosure. |
| [docs/en/flashing.md](docs/en/flashing.md) | How to flash from scratch on Windows and how to update over Wi-Fi. |
| [docs/en/first-boot.md](docs/en/first-boot.md) | First power-up step by step and calibration. |
| [docs/en/pranks.md](docs/en/pranks.md) | Character, mood, prank choice, learning, every prank and reflex. |
| [docs/en/web-panel.md](docs/en/web-panel.md) | Web panel, film mode, JSON API. |
| [docs/en/troubleshooting.md](docs/en/troubleshooting.md) | Problems by module. |
| [docs/en/testing.md](docs/en/testing.md) | Host tests, the console on the USB port, the self-test, log tags, bring-up module by module. |
| [ROADMAP.md](ROADMAP.md) | Roadmap by version and the GitHub workflow: issues, branches, pull requests, releases (Russian). |
| [ARCHITECTURE.md](ARCHITECTURE.md) | How the firmware is built. |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Rules for code and new pranks. |
| [TRADEMARKS.md](TRADEMARKS.md) | Rules for using the name and the character. |
| [hardware/README.md](hardware/README.md) | Folder for board schematics and enclosure models. |

## Support the project

The project is open and free. You can support the author on two platforms.

| Platform | Link |
|---|---|
| Boosty | https://boosty.to/olerast/donate |
| Patreon | https://www.patreon.com/cw/_olerast |

## Licences and name

| What | Licence |
|---|---|
| Firmware, tests, scripts: `src/`, `test/`, `tools/` | [GPL-3.0](LICENSE) |
| Schematics, boards, enclosure models: `hardware/` | [CERN-OHL-S-2.0](hardware/LICENSE) |
| Documentation: `README`, `docs/` | [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) |

Anyone may build the robot, change the firmware and sell their own builds under their own name. Modified code and modified designs are published under the same licences.

The name olerast, the name Troll Bot and the character of the robot are not covered by these licences. You may not sell your robot under the name Troll Bot or olerast without permission from the author. Details are in [TRADEMARKS.md](TRADEMARKS.md).

The sounds of the robot are synthesised by the script `tools/gen_sounds.py`. There are no third-party recordings in the project.

## How to add your own prank

A prank is one file in `src/pranks/`. It is a class derived from `Prank`: a state machine on timers, without `delay()` and without Arduino calls. You add a prank in four steps.

1. Declare the class in `src/pranks/pranks.h`.
2. Write the implementation in `src/pranks/name.cpp`.
3. Add the object to `src/pranks/registry.cpp`.
4. Check the prank with the host tests using `pio test -e native -e native_lite`: the first environment builds the Full firmware, the second the Lite one.

The rules, a sample prank and the pull request requirements are in [CONTRIBUTING.md](CONTRIBUTING.md).
