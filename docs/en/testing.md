# Testing the robot

[Русская версия](../testing.md)

The firmware has three ways to check itself. The host tests run the brain and all pranks without a board, separately for the Full and the Lite version. The console on the USB port takes commands and answers with tagged lines. The self-test goes through the modules of the robot one by one and prints one line per module.

The firmware has not run on an assembled robot yet. The host tests pass and the firmware for the board builds without errors. The console and the self-test are written from the driver code and have not been tried on hardware.

## Host tests

The brain and the pranks contain no Arduino calls. PlatformIO builds them with the compiler of the computer in two environments: `native` builds the code as for the Full version, `native_lite` as for the Lite version with the flag `TROLL_LITE=1`. On Windows you need MinGW-w64, and the folder with `g++.exe` has to be in `PATH`.

```
pio test -e native -e native_lite
pio test -e native_lite -f test_pranks
pio test -e native -v
```

The first command runs both suites for both versions. The second runs one suite for one version. The third prints every test on its own line.

| Suite | Tests in Full | Tests in Lite | What it checks |
|---|---|---|---|
| `test_brain` | 35 | 35 | The brain with recording stubs for the body: scheduling, learning, reflexes, battery, sleep, commands, pause, log lines. |
| `test_pranks` | 69 | 56 | All pranks on a model of the robot: 17 in Full, 14 in Lite. The tests of the driving pranks are built only in Full, the tests of the Lite branches of `dodge` and `phone_vib` only in Lite. |

The model of the robot is in `test/common/sim_robot.h`. Its time moves in steps of 20 ms, the period of the brain task.

| Part of the model | What it does |
|---|---|
| Motors | A maneuver takes a set time and ends in success or failure. The test decides which. |
| Servos | A gesture stays busy for as many milliseconds as it takes in `src/hal/motion.cpp`. The model tracks the position of the paw. |
| Sound | The model records every sound and stays busy while it plays. |
| Face | The model records expressions, captions and the state of the screen. |
| Sensors | The readings follow the script of the test: ToF, edge sensors, touch, microphone, radar, button. While the robot makes a sound or moves, and for 0.4 seconds after, the microphone reads zero. |

For every prank the tests check five conditions.

1. The prank reaches its payoff. Sounds, gestures, maneuvers and captions come in the given order.
2. The prank ends when a maneuver fails, when there is no object on the desk and when the owner does not react.
3. After `abort()` at several points the motors stand still, the paw is retracted, the screen is on and the face is neutral.
4. In film mode the prank is shorter than in normal mode.
5. The prank ends before its time limit. When the limit is exceeded, the test fails with the message `watchdog`.

One more test feeds random sensor readings to the prank. The prank has to end and leave the motors, the paw and the screen in order.

## Serial monitor

The cable goes into the `USB` connector of the board. The port runs at 115200.

```
pio device list
pio device monitor --echo
```

The first command shows the name of the port, for example `COM5`. The second opens the monitor. With `--echo` the monitor shows the letters you type. A command is sent with Enter. Ctrl+C leaves the monitor. Close the monitor before uploading firmware, otherwise the port is busy.

A program is better served by the script `tools/troll_console.py`. It opens the port, sends one command and prints the answer up to the line `[CON] ok` or `[CON] err`. For the self-test it waits for the line `[SELFTEST] SUMMARY`.

```
python tools/troll_console.py --port COM5 status
python tools/troll_console.py --port COM5 --timeout 120 selftest
python tools/troll_console.py --port COM5 --listen 30
```

The third command sends nothing and prints the log for 30 seconds. The script needs the `pyserial` package, which is installed together with PlatformIO. Without `--port` the script takes the first port whose description mentions Espressif, CP210 or CH34.

| Exit code | Meaning |
|---|---|
| 0 | The answer is complete. |
| 1 | The robot answered `[CON] err`, or the self-test report contains `FAIL`. |
| 2 | No end of the answer within the time given by `--timeout`. The default is 15 seconds. |
| 3 | The port could not be opened. |

## Console commands

The console reads one command per line. Commands are not case sensitive. Every command ends with the line `[CON] ok` followed by the command, or with the line `[CON] err` and the cause in the `reason` field.

| Command | What it does | Answer lines |
|---|---|---|
| `help` | Prints the list of commands. | `[HELP]` |
| `status` | State of the brain, current prank, flags, memory, network, battery. | `[STATUS]` |
| `mood` | The four mood dials. | `[MOOD]` |
| `pranks` | Every prank with its learned weight, runs and reactions. | `[PRANK]` |
| `sensors` | One snapshot of all sensors. | `[SENS]` |
| `sensors watch 500` | Prints a snapshot every 500 ms. The shortest period is 100 ms. | `[SENS]` |
| `sensors stop` | Stops `sensors watch`. | |
| `events on`, `events off` | Switches the line for every event the brain receives. Off after boot. | `[EV]` |
| `brain off` | Pauses the brain: no pranks, no reflexes, no fidgeting, the mood does not change. The body answers to commands only. | `[BRAIN] paused` |
| `brain on` | Ends the pause. | `[BRAIN] resumed` |
| `film on`, `film off` | Film mode. | |
| `prank stare` | Starts a prank by its name from the `pranks` list. | `[BRAIN] prank start` |
| `stop` | Stops the prank and the wheels. | `[BRAIN] prank end` |
| `say scream` | Plays a sound by name or number. The `wav` field of the answer tells whether the file exists. | |
| `face evil` | Sets an expression by name or number. | |
| `gesture tail_wag` | Starts a gesture by name or number. | |
| `man forward 10` | Starts a maneuver by name or number. The parameter is centimetres, degrees, seconds or milliseconds. | `[MAN]` |
| `drive 0.3 0.3 300` | Turns the left and the right wheel at a speed from -1 to 1 for the given number of milliseconds, 2000 at most. The protection against falling off the desk stays on. | |
| `servo 1 85` | Moves the servo of channel 0-5 to an angle of 0-180 degrees. | |
| `selftest` | Tests every module except the motors. | `[SELFTEST]` |
| `selftest touch mic` | Tests the named modules. | `[SELFTEST]` |
| `selftest motors` | Tests the motors. Works only while the robot is lifted. | `[SELFTEST]` |
| `selftest motors force` | Tests the motors on the desk. The robot moves a few centimetres. | `[SELFTEST]` |
| `cal cliff` | Calibrates the edge sensors and stores the thresholds. The robot stands on the desk with all three sensors over it. | `[CAL]` |
| `cal touch` | Calibrates the touch pads. Hands off. | `[CAL]` |
| `heading reset` | Resets the heading: the owner is where the robot faces now. | |
| `reboot` | Restarts the firmware. | |

The names of sounds, faces, gestures and maneuvers are the ones from the tables in [web-panel.md](web-panel.md). Names are written in Latin letters with underscores: `look_at_owner`, `paw_swipe`, `go_to_edge`, `turn_to_heading`.

The console passes `prank`, `stop`, `say`, `face`, `gesture`, `man`, `brain` and `film` to the brain through the same command queue the web panel uses. `drive` and `servo` go to the task that runs the motors and the servos. While the brain is running it may override them with a prank or a reflex. Type `brain off` for the time of the bring-up.

The pause lasts until `brain on` or a reboot. A paused robot does not go into deep sleep.

## Self-test report

The self-test pauses the brain, tests the modules and ends the pause. A brain that was paused before stays paused. The self-test does not start while a firmware update is running.

A report line has five parts.

```
[SELFTEST] cliff PASS fl_raw=812 fl_base=805 fl_thr=1105 fl_edge=0 ... ; ok
```

| Part | Example | Meaning |
|---|---|---|
| Tag | `[SELFTEST]` | The line belongs to the self-test. |
| Module | `cliff` | The name of the module from the module table. |
| Verdict | `PASS` | One of the four words from the verdict table. |
| Data | `fl_raw=812` | `key=value` pairs separated by spaces. |
| Hint | `ok` | The text after the semicolon. With `FAIL`, `SKIP` and `CHECK` it says what to do. The hint is English in the log and Russian in the web panel. |

The numbers in the example are made up, they do not come from a robot.

| Verdict | Meaning |
|---|---|
| `PASS` | The firmware tested the module by itself, it works. |
| `FAIL` | The firmware tested the module by itself, it is faulty. |
| `CHECK` | Only a person can judge: look at the screen, listen to the sound, touch a pad. |
| `SKIP` | The module was not found or the test does not apply to it. |

While the self-test waits for a person, it prints a line with the word `WAIT` in place of the verdict. The hint says what to do, the `timeout_s` field is the waiting time in seconds.

```
[SELFTEST] touch WAIT pad=head timeout_s=5 ; touch the HEAD pad now
```

The report starts with the line `[SELFTEST] START` and ends with the line `[SELFTEST] SUMMARY pass=.. fail=.. skip=.. check=..`. When the brain did not pause within 1.5 seconds or a firmware update began, the `SUMMARY` line ends with the field `aborted` and the cause.

### Self-test modules

| Module | What is tested | `FAIL` when | `CHECK` or `SKIP` when |
|---|---|---|---|
| `board` | Chip, flash size, PSRAM size and free PSRAM, free heap, reset reason, firmware version. | No PSRAM, flash smaller than 16 MB, the last reset came from a brownout, a crash or a watchdog. | |
| `fs` | The LittleFS partition and the files `/sounds/*.wav`: WAV, 16 kHz, mono, 16 bit. | The partition is not mounted, there are no files, a file has another format. | |
| `power` | Battery voltage, percent, charging, the level of the module power pin GPIO 3. | The module power line is off. | `SKIP` when no battery is measured. |
| `i2c` | A scan of the bus addresses. 0x68, 0x29 and 0x40 are expected. Address 0x70 belongs to the PCA9685 board. | One of the three modules does not answer. | |
| `imu` | The magnitude of the acceleration at rest, the gyro noise over one second, the gyro bias. | Acceleration outside 0.9-1.1 g or noise above 1.5 degrees per second. | `CHECK` when the robot moved. `SKIP` when the MPU6050 was not found. |
| `tof` | The ToF reading over half a second. | | `SKIP` when the VL53L0X was not found. |
| `cliff` | Reading, reading over the desk and threshold of every sensor. | The reading is 0 or 4095 all the time: the sensor is unplugged or the input floats. | `CHECK` when a sensor has no threshold or sees an edge. |
| `touch` | Reading, reading at rest and threshold of every pad. Then every pad gets 5 seconds, and the report carries the rise of the reading in percent. | The reading is 0, or the pad is pressed before anybody was asked to touch it. | `CHECK` when a pad did not react within 5 seconds. |
| `mic` | The envelope in silence over one second. Then 5 seconds of waiting for a clap. | The reading does not change and is 0. | `CHECK` when no clap was heard or the level in silence is above the talk threshold. |
| `radar` | Number of frames received, presence of a person, distance. | | `SKIP` when there are no frames. |
| `display` | A test pattern stays on the screen for 5 seconds: four coloured corners, a white frame, the word `TEST`. | The display driver did not start. | Always `CHECK`. |
| `buzzer` | Three beeps: 1000, 2000 and 3000 Hz. | | Always `CHECK`. |
| `speaker` | The sound `notification.wav` from the speaker. | The I2S driver did not start. | `CHECK` after the sound. `SKIP` when the file is missing. |
| `servos` | Every channel in turn: centre, plus 10 degrees, minus 10 degrees, centre. The servos are relaxed at the end. | | `CHECK` after the movement. `SKIP` when the PCA9685 was not found. |
| `motors` | Every wheel 0.3 seconds forward and 0.3 seconds back at low speed. | | `CHECK` after the movement. `SKIP` when the robot stands on the desk and the word `force` is missing, and when the wheels are switched off in the settings. |
| `wifi` | Mode, network name, signal level, address, access point, time. | A network is saved but there is no connection. | |

The corners of the test pattern: red top left, green top right, blue bottom left, yellow bottom right.

In Full the robot counts as lifted when all three edge sensors are calibrated and see nothing under them. Without that `selftest motors` does not turn the wheels. In Lite the MPU6050 detects a lift, and the `cliff` and `motors` items of the self-test answer `SKIP reason=lite`.

## Log tags

Every tagged line takes one line of the log. Values are written as `key=value` pairs. The untagged messages of the drivers are unchanged, they start with the time and the file name.

| Tag | When it is printed | Example |
|---|---|---|
| `[BOOT]` | At the end of the boot: version, reset and wake reason, modules found, memory, settings without passwords, network. A line about the radar follows 3.5 seconds later. | `[BOOT] fw=0.1.0 reset=power_on wake=none boot_ms=5200` |
| `[EV]` | For every event the brain receives. Switched on with `events on`. The `Tick1s` event is not printed. | `[EV] t=81234 TouchHead arg=0` |
| `[BRAIN]` | State change, start and end of a prank, result of learning, time to the next prank, refused start, pause. | `[BRAIN] state idle -> prank` |
| `[MOOD]` | Once a minute and on the `mood` command. | `[MOOD] bored=31.5 grudge=0.0 bold=50.0 fatigue=10.0` |
| `[MAN]` | Start, end, failure and cancellation of a maneuver. | `[MAN] go_to_edge failed reason=timeout` |
| `[SENS]` | On the `sensors` command and with the period of `sensors watch`. The line carries every field of the sensor snapshot. | `[SENS] t=81240 ax=0.01 ...` |
| `[SELFTEST]` | During the self-test. | `[SELFTEST] SUMMARY pass=9 fail=0 skip=2 check=4` |
| `[CAL]` | After `cal cliff` and `cal touch`. | `[CAL] touch pct=130 head_base=30100 ...` |
| `[NET]` | When Wi-Fi connects or drops, when the access point comes up or goes down. | `[NET] wifi up ip=192.168.1.50 rssi=-58 host=troll.local` |
| `[STATUS]`, `[PRANK]`, `[HELP]` | Answers to `status`, `pranks`, `help`. | |
| `[CON]` | The last line of the answer to a command. | `[CON] err prank reason=unknown_prank,_type_pranks` |

The numbers in the examples are made up.

### Brain lines

| Line | Meaning |
|---|---|
| `[BRAIN] state A -> B` | The brain went from state A to state B. State names: `boot`, `sleep`, `idle`, `scheming`, `prank`, `reflex`, `held`, `falling`, `dead`, `offended`, `low_battery`. |
| `[BRAIN] prank start <name> forced=<0 or 1>` | A prank began. `forced=1` means it was started by a command or by the fake button. |
| `[BRAIN] prank end <name> aborted=<0 or 1> reacted=<0 or 1> learned=<weight>` | The prank ended. `aborted=1` means a reflex, a command or the pause cut it short. `reacted` and `learned` show the values at that moment. |
| `[BRAIN] learn <name> reacted=<0 or 1> learned=<weight> runs=<count>` | The reaction window closed and the weight of the prank was updated. |
| `[BRAIN] next prank in <seconds> s` | The time of the next prank was set. |
| `[BRAIN] prank refused <name> reason=<cause>` | The prank was not started. Causes: `unknown`, `paused`, `wheels_off`, `not_on_desk`. |
| `[BRAIN] paused`, `[BRAIN] resumed` | The pause began and ended. |

### Reasons for a failed maneuver

| `reason` field | What happened |
|---|---|
| `timeout` | The maneuver did not finish within its time. |
| `no_object` | `follow_edge` found no object in 25 seconds. |
| `cliff` | An edge sensor saw a void in the direction of travel. |
| `rear_void` | The rear sensor is over a void, a turn is not possible. |
| `blocked` | The ToF sensor saw an obstacle closer than 60 mm. |
| `turn_timeout` | The turn did not reach its angle in 4 seconds. |
| `align` | `align_edge_right` did not line up within three corrections. |
| `not_on_desk` | The robot is lifted, flipped or falling. |
| `stale_sensors` | The sensor data is older than 60 ms. |
| `wheels_off` | The wheels are switched off in the settings or a firmware update is running. |

## Bring-up module by module

The order in which the modules are connected and the wiring are described in [first-boot.md](first-boot.md) and [wiring.md](wiring.md). This section adds the console commands to every step. The hint after the semicolon of a `FAIL` or `CHECK` line says which wire to check.

### Preparation

1. Flash the board and open the serial monitor.
2. Wait for the line `[BOOT] console ready, type help`.
3. Type `brain off`. The robot stops pranking and stops answering to touch.
4. Type `events on`.

### Board, memory and screen

1. Type `selftest board fs power`.
2. The `board` line has to show `flash_mb=16` and a `psram_kb` above zero.
3. In the `fs` line the field `wav_ok` is the number of good sound files. If it is 0, do steps 5 and 8 of [flashing.md](flashing.md).
4. Type `selftest display` and compare the screen with the description of the test pattern.
5. Type `face evil`, then `face neutral`. The evil face has red-orange eyes.

### Sensors on the I2C bus

1. Type `selftest i2c`. The fields `mpu6050`, `vl53l0x` and `pca9685` are 1 for the modules that were found.
2. Type `selftest imu tof`. The robot stands on the desk, hands off.
3. Type `sensors watch 500`.
4. Lift the nose of the robot. The `pitch` field becomes positive.
5. Turn the robot clockwise, seen from above. The `heading` field grows.
6. Hold your palm 10 cm in front of the ToF sensor. The `tof` field shows about 100, the `object` field is 1.
7. Type `sensors stop`.

### Touch pads, edge sensors, microphone

1. Take your hands off and type `cal touch`.
2. Type `selftest touch` and touch the pads as the `WAIT` lines ask. Every pad has to show `touched=1` in the report.
3. Touch the head once more. An `[EV]` line with the `TouchHead` event appears in the log.
4. Put the robot on the desk with all three edge sensors over it and type `cal cliff`. The `[CAL]` line has to show `accepted=1`.
5. Type `selftest cliff`.
6. Move the robot so that a front corner hangs over the edge of the desk and type `sensors`. The `cliff` field shows 1 for that sensor.
7. Type `selftest mic` and clap your hands after the `WAIT` line.

### Battery, radar, sound

1. Connect the battery and type `selftest power`. Compare the `vbat` field with the reading of a multimeter.
2. Type `selftest radar`. The `present` field is 1 when a person sits in front of the robot.
3. Type `selftest buzzer speaker`.
4. Type `say scream`. `wav=1` in the answer means the sound comes from the speaker.

### Servos

1. Type `selftest servos` and watch the order: head, paw, jaw, left ear, right ear, tail.
2. To test one channel type `servo 1 85`. The first number is the channel, the second is the angle.
3. Type `gesture relax`. The servos go to the neutral pose and relax.

### Motors

1. Lift the robot so that the three edge sensors see nothing.
2. Type `selftest motors`. The wheels turn one after another: left forward, left back, right forward, right back.
3. Put the robot on the desk and type `drive 0.3 0.3 300`. Both wheels turn forward for 0.3 seconds.
4. Move the robot away from the edge and type `man go_to_edge`. The lines `[MAN] go_to_edge start` and `[MAN] go_to_edge done` appear in the log.

Do the first drives on the desk by the rules from the section "On the desk" of [first-boot.md](first-boot.md).

### Network and the full test

1. Type `selftest wifi`. The `ip` field is the address of the panel.
2. Type `selftest`. The test takes up to 40 seconds. On the way it asks you to touch the three pads and to clap.
3. Type `events off`, then `brain on`.
4. Type `film on`, then `prank stare`. The lines `[BRAIN] prank start stare forced=1` and `[BRAIN] prank end stare aborted=0` appear in the log.
5. Type `film off`.

## Self-test in the web panel

The "Датчики" tab has a block "Самопроверка" with three buttons.

| Button | What it does |
|---|---|
| Проверить всё | Starts the test of every module except the motors. |
| Проверить моторы | Starts the motor test. The robot has to be lifted. |
| Проверить модуль | Starts the test of the module chosen in the list. |

The results appear under the buttons as the test goes on. Every module shows its verdict, its data and the Russian hint. The API addresses are described in [web-panel.md](web-panel.md).

## What to attach to a bug report

1. The `[BOOT]` lines of the log.
2. The report of the `selftest` command from the `START` line to the `SUMMARY` line.
3. The answer to the `status` command.

Before sending, remove the name of your Wi-Fi network and the line `settings: device password` from the log.
