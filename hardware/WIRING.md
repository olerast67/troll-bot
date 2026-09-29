# Troll Bot wiring

Board: ESP32-S3-DevKitC-1 N16R8. Every pin below comes from `src/config.h`; if you change a pin, change it there, nowhere else.

Pins you must not use on this board: GPIO 26..37 (flash and octal PSRAM), GPIO 19/20 (native USB, the serial console), GPIO 43/44 (UART0), GPIO 3/45/46 (strapping). GPIO 0 is a strapping pin too, but it is only sampled after boot as the fake power button, so it cannot interfere with flashing. ADC2 (GPIO 11..14 as analog) is unusable while Wi-Fi is on, so every analog input sits on ADC1 (GPIO 1..10). After the table below the pin budget is essentially spent.

## Wiring table

### I2C bus (shared)

| Signal | GPIO | Notes |
|---|---|---|
| SDA | 8 | 400 kHz |
| SCL | 9 | |

Three devices share the bus. Most breakout modules carry their own 4.7k or 10k pull-ups; three sets in parallel are still fine at 400 kHz with short wires. Keep the bus wires under 15 cm.

| Device | Address | Power | Notes |
|---|---|---|---|
| MPU6050 | 0x68 | 3V3 | AD0 to GND (or leave: the module pulls it down). Mount flat, see "IMU orientation" |
| PCA9685 | 0x40 | VCC 3V3, V+ from the 5 V servo rail | no address jumpers soldered. OE to GND or floating (the module pulls it down) |
| VL53L0X | 0x29 | 3V3 | XSHUT and GPIO1 unused |

### Display 128×128 SPI

Default panel: 1.44" ST7735S. 1.5" SSD1351 OLED with `-DTROLL_PANEL_SSD1351=1` instead of `-DTROLL_PANEL_ST7735=1` in `platformio.ini`.

| Display pin | GPIO | Notes |
|---|---|---|
| SCK / CLK | 40 | 40 MHz; drop `TFT_SPI_HZ` to 27 MHz if the picture tears |
| MOSI / SDA / DIN | 41 | |
| CS | 42 | |
| DC / A0 | 39 | |
| RST / RES | 38 | |
| BL / LED | 3V3 | backlight always on; "screen off" is drawn black |
| VCC | 3V3 | |
| GND | GND | |

### Motors: 2× N20 via DRV8833

| DRV8833 pin | GPIO / rail | Notes |
|---|---|---|
| AIN1 | 15 | left motor |
| AIN2 | 16 | left motor |
| BIN1 | 17 | right motor |
| BIN2 | 18 | right motor |
| AOUT1 / AOUT2 | left motor | swap the wires or set `MOTOR_LEFT_INVERT 1` if it runs backwards |
| BOUT1 / BOUT2 | right motor | same, `MOTOR_RIGHT_INVERT` |
| VM | 5 V rail | not the board's 5V pin |
| nSLEEP / EEP | 3V3 | most modules pull it up already; tie it high to be sure |
| GND | GND | common |

IN/IN mode with slow-decay PWM at 20 kHz, 8 bit. N20 gearmotors rated 6 V, 1:100 to 1:150, run fine at 5 V. Wheels 30–40 mm; a ball caster at the rear.

### Cliff sensors: 3× TCRT5000 breakout (analog A0)

| Sensor | GPIO | Position |
|---|---|---|
| FL | 4 | front-left corner, ahead of the wheel contact patch |
| FR | 5 | front-right corner, next to the paw |
| REAR | 6 | rear centre, at the caster |

Use the A0 (analog) pin of the module, not D0. Power the modules from 3V3: the A0 line is the phototransistor collector pulled up to VCC, and at 5 V it can reach 5 V on an ESP pin. Point them straight down, 3–8 mm above the desk. Reflection pulls the reading down, void pushes it up. Thresholds auto-calibrate at boot on the desk (`CLIFF_MARGIN_PCT`, `CLIFF_MIN_DELTA`); they can also be recalibrated from the panel or fixed in settings. All three seeing void at once with no free-fall means "lifted", so the rear sensor matters even if the robot never drives backwards.

### Microphone: MAX4466

| Mic pin | GPIO / rail |
|---|---|
| OUT | 7 |
| VCC | 3V3 |
| GND | GND |

Set the gain trimmer so that normal talking at one metre moves the envelope in the panel's sensor tab and a clap spikes it. Mount it away from the buzzer, the speaker and the motors, in a bit of foam, with a hole in the shell.

### Battery divider

| | |
|---|---|
| BAT+ (after the real switch) | 100k to GPIO 1 |
| GPIO 1 | 100k to GND, 100 nF to GND |

1S LiPo, `VBAT_DIVIDER 2.0`. Thresholds in `config.h`: full 4.15 V, low 3.50 V (sleepy face, complaints, no pranks), critical 3.35 V (says goodbye, deep sleep), above 4.25 V means the charger is connected. The divider sits after the switch so an unpowered ESP never sees voltage on its pin. The reading uses the calibrated millivolt ADC path, so it is within a few tens of millivolts; compare with a multimeter once.

### Touch pads (ESP32-S3 touch peripheral)

| Pad | GPIO | Touch channel |
|---|---|---|
| Head | 10 | T10 |
| Back | 11 | T11 |
| Nose | 12 | T12 |

Copper tape on the inside of the shell (plastic up to about 2 mm works), one wire each, as short as possible and away from motor and servo wires. No pull-ups, no resistors. On the S3 the raw value rises on touch; touched means raw above 130 % of a slowly tracked baseline (`TOUCH_THRESHOLD_PCT`, changeable in settings). The head pad is also the deep-sleep wake source.

### Buzzer (passive)

| | |
|---|---|
| GPIO 2 | 1k resistor to the base of an NPN (S8050, 2N2222, BC337) |
| Emitter | GND |
| Collector | buzzer −, buzzer + to 3V3 (or 5 V for more volume) |

A passive buzzer, not an active one with a built-in oscillator: the firmware plays tones through LEDC. If your buzzer is the magnetic kind, put a small diode across it (cathode to the supply).

### Speaker: MAX98357A on I2S

| MAX98357A pin | GPIO / rail | Notes |
|---|---|---|
| BCLK | 13 | |
| LRC / WS | 14 | |
| DIN | 48 | |
| VIN | 5 V rail | works from 3V3 too, quieter |
| GND | GND | |
| GAIN | floating (9 dB) or GND (12 dB) | |
| SD | floating | amplifier enabled, mono mix |
| + / − | speaker 4–8 Ω, 2–3 W | |

WAV files: 16 kHz, mono, 16-bit PCM, in `data/sounds/`. Volume is applied in software.

### Radar: HLK-LD2410C on UART1

| Radar pin | GPIO / rail | Notes |
|---|---|---|
| TX | 21 (ESP RX) | 3.3 V logic from the radar |
| RX | 47 (ESP TX) | |
| VCC | 5 V rail | the module needs 5 V, its logic is 3.3 V |
| GND | GND | |
| OUT | unused | |

256000 baud, the factory default. The firmware parses the basic report frames itself, no library. Mount it on the front of the robot, antenna side facing the owner, nothing metallic in front of it (a plastic shell is fine). It gives distance only, no angle.

### Fake power button

The devkit's BOOT button on GPIO 0. If the board sits inside a shell, wire an external momentary button between GPIO 0 and GND; the onboard pull-up is already there. Short press: the `no_off` prank (three stages of refusal). Long press over 1.5 s: `FakeButtonLong`. It is sampled only after boot, so flashing with the same button still works.

### Servos on PCA9685 (50 Hz)

| Channel | Servo | Config limits (degrees) |
|---|---|---|
| 0 | head pan, 0 = straight ahead | `SRV_HEAD_CENTER 90`, `SRV_HEAD_RANGE 70` |
| 1 | paw, front-right | `SRV_PAW_RETRACTED 20`, `SRV_PAW_EXTENDED 150` |
| 2 | jaw | `SRV_JAW_CLOSED 80`, `SRV_JAW_OPEN 130` |
| 3 | ear left | `SRV_EAR_DOWN 40`, `SRV_EAR_UP 130` |
| 4 | ear right | same |
| 5 | tail | `SRV_TAIL_CENTER 90`, `SRV_TAIL_RANGE 50` |

Pulse 500–2500 µs. SG90 or MG90S; the paw benefits from a metal-gear MG90S. Idle servos are detached after 4 s (`SERVO_RELAX_AFTER_MS`) so they stop buzzing and stop drawing current. Tune the limits in `config.h` to your build before you let the paw swing: a paw that hits the ToF sensor or the shell will strip its gears.

## Power scheme

```
 LiPo 1S 2000-3000 mAh ── protection (DW01 + 8205) ── TP4056 charger (USB-C in)
                                                          │
                                        BAT+ ─────────── hidden slide switch (bottom of the robot)
                                                          │
                                 100k/100k divider → GPIO 1     boost 3.7 V → 5 V, 3 A
                                                                       │
                                            ┌──────────────────────────┼─────────────────────────┐
                                            │                          │                         │
                                   470-1000 µF cap             Schottky SS34               DRV8833 VM
                                   PCA9685 V+ (servos)         → devkit 5V pin             MAX98357A VIN
                                                                       │                   LD2410C VCC
                                                                 devkit 3V3 LDO
                                                                       │
                                            display, MPU6050, VL53L0X, PCA9685 VCC, TCRT5000 ×3,
                                            MAX4466, buzzer, DRV8833 nSLEEP
```

Rules that came from experience:

- Servos and motors run from the boost output, never from the devkit's 5V pin. Six servos starting at once pull a couple of amps for a moment; the board's USB path cannot supply it and the ESP resets.
- 470–1000 µF electrolytic right at the PCA9685 V+ terminal, plus 100 nF next to it. Another 220 µF at the DRV8833 VM does no harm.
- One common ground. Star it at the boost output; run the servo ground and the logic ground back to that point separately rather than daisy-chaining through the devkit.
- A Schottky diode (SS34 or similar) from the boost 5 V into the devkit's 5V pin. The devkit's own USB path has a diode, so when you plug in USB for flashing the two supplies do not fight, and the diode drop (about 0.3 V) still leaves enough for the 3V3 regulator.
- The real switch sits in the battery line between the protection board and the boost input, on the bottom of the robot where a hand does not find it by accident. The BOOT button on top is the "power button" the owner is meant to find. That is the whole `no_off` prank.
- TP4056 with the protection chips onboard (the three-chip module) or a separate DW01+8205 board. Charging current 1 A by default (R_PROG 1.2k); with a 2000 mAh cell that is fine. Charging happens with the switch in either position; the robot notices the charger by the battery voltage rising above 4.25 V.
- The divider is after the switch. With the switch off the ESP is unpowered and must not see battery voltage on GPIO 1.
- Use a cell with tabs or a pouch cell with a JST plug; solder nothing directly to a bare 18650.

Consumption for sizing: idle with the screen on around 150 mA at 5 V, Wi-Fi bursts to 400 mA, driving 600–800 mA, a paw swipe with every servo attached briefly over 1.5 A.

## Mechanical notes

Frame convention throughout the firmware: x forward, y left, z up. Heading 0 is where the owner sat when the robot booted (or when "reset heading" was pressed); heading grows clockwise from above.

- Paw: front-right, sweeps outward to the right. Because of that the robot always follows the desk edge with the edge on its right side, and `cat_mug` searches for the mug along that edge. Mount the paw so that at `SRV_PAW_EXTENDED` the tip reaches past the wheel and past the ToF sensor's field of view.
- Cliff sensors: FL and FR under the front corners, ahead of the wheels, 3–8 mm above the desk; REAR under the caster. `GoToEdge` creeps forward until a front sensor fires and backs off 2 cm, so a sensor mounted behind the wheel axle would let the wheel drop first.
- ToF VL53L0X: front centre, at paw height, looking forward, level. It must see the mug (`TOF_OBJECT_MM 110`) and, when the robot sits on the desk facing you, your face when you lean in (`TOF_LEAN_IN_MM 150`) and a hand coming (`TOF_HAND_MM 200`).
- Radar: front, behind plastic, facing the owner. Not behind the display module's metal frame or a battery.
- IMU orientation: the MPU6050 board flat, its printed X arrow pointing forward, Y arrow pointing left, Z up. If it has to sit differently, `Imu::setAxisMap` in `src/hal/imu.h` remaps the axes (±1..±3 per axis); the default is identity. Check in the sensors tab: `az` about +1 at rest, `ax` goes positive when you tilt the nose down, `gz` goes positive when you turn the robot clockwise from above.
- Touch pads: head on top of the shell, back behind the head, nose on the front below the screen. They are capacitive, so the wires themselves are sensitive: keep them short and away from anything switching.
- Display: front, slightly tilted up toward the owner's face.
- Mic: somewhere on the top or front, in foam, away from the speaker.
- Speaker: bottom or back with a grille of holes; the desk acts as a sound board.
- Centre of gravity low: battery at the bottom, so a paw swipe or an `EdgePeek` with the nose hanging over the edge does not tip the robot.
- Leave the devkit's USB connector reachable through the shell, or plan on OTA updates only.

## First power-up checklist

1. Before the battery goes in: multimeter check for shorts between 5 V, 3V3 and GND. Boost output at 5.0–5.2 V with no load. Polarity of every module's VCC/GND.
2. Leave the DRV8833 VM and the PCA9685 V+ disconnected for the first boot. Power the devkit from USB only. The logic on every module still runs; nothing can move.
3. Flash: `pio run -t upload`, then `pio run -t uploadfs` (after `python tools/gen_sounds.py`). Open `pio device monitor` and check the boot log: `IMU: MPU6050 ready`, ToF found, radar frames arriving, PCA9685 found, LittleFS mounted. A missing module logs once and the robot carries on without it.
4. Connect to `TROLL-xxxx`, password `trolltroll`, open `http://192.168.4.1`. Set toxicity to 0 for now and turn the wheels off in settings.
5. Sensors tab, one line at a time:
   - touch raw values jump above the baseline when you touch each pad, and only that pad;
   - cliff raw values are low on the desk and rise when you lift each corner over the edge;
   - `az` near 1, `ax` and `ay` near 0, heading stays put when the robot is still (if it drifts, redo the boot with the robot really still);
   - `vbat` matches the multimeter, `charging` flips when the charger is plugged in;
   - mic envelope moves when you talk, spikes when you clap;
   - radar `present` when you sit in front, `distCm` plausible.
6. Connect the servo rail. In film mode try each gesture. Watch the paw: it must not hit the ToF sensor or the shell at either end. Adjust the `SRV_*` limits in `config.h`, reflash. Head pan centred means straight ahead.
7. Connect the motor rail. Drive pad at low speed: forward is forward, left is left. Fix `MOTOR_*_INVERT` if not. Then, on a desk with a pillow on the floor and a hand ready, drive slowly toward the edge: the robot must stop on its own. Only then try `GoToEdge` from the maneuver list.
8. Calibrate cliff on the desk it will live on. Sit where you usually sit, face the robot toward yourself, press "reset heading".
9. Enable the wheels, set toxicity, quiet hours and the time zone, set Wi-Fi credentials. Reboot, leave it alone for 15 minutes, and see what it comes up with.
