# How to wire it

[Русская версия](../wiring.md)

The board of the robot is an ESP32-S3-DevKitC-1 N16R8. Pin numbers are taken from `src/config.h`. If you move a module to another pin, change the number in that file: no other code contains pin numbers.

The scheme is based on the code and has not been tested on hardware yet. The first robot is being assembled on a breadboard from ready-made modules.

Before every change in the wiring, disconnect the power: both the battery switch and the USB cable.

## The Lite version

Lite is built on the same board without the chassis. The tables below apply to both versions except the sections "Motors and DRV8833" and "TCRT5000 cliff sensors". What is connected in Lite is collected in one table.

| Module | Board pins | Note |
|---|---|---|
| ST7735S display | GPIO 40, 41, 42, 39, 38 | As in Full. |
| MPU6050, VL53L0X, PCA9685 | GPIO 8 SDA, GPIO 9 SCL | As in Full. |
| Servos | PCA9685 channels 0, 3, 4 | Head, left ear, right ear. Channels 1, 2 and 5 are empty, the firmware writes nothing to them. |
| MAX4466 microphone | GPIO 7 | |
| Battery divider | GPIO 1 | |
| Touch pads | GPIO 10, 11, 12 | |
| Buzzer | GPIO 2 | |
| MAX98357A amplifier | GPIO 13, 14, 48 | |
| LD2410C radar | GPIO 21, 47 | |
| BOOT button | GPIO 0 | |
| Module power switch | GPIO 3 | |

Free pins in Lite: GPIO 4, 5, 6 (ADC and touch) and GPIO 15, 16, 17, 18. The Lite firmware does not touch them; no jumpers on GPIO 4-6 are needed. The 5 V rail in Lite feeds the PCA9685, the amplifier and the radar; there is no DRV8833 in the scheme.

A lift is detected in Lite from the MPU6050: a jolt of acceleration on a still robot after which it keeps moving for 0.35 seconds or is tilted by more than 14 degrees. A robot held level and still in a hand for 0.8 seconds counts as put down. The thresholds are in `src/config.h` in the `IMU_LIFT_*` block.

## Power scheme

```mermaid
flowchart TD
    BAT["LiPo 1S battery with protection board"] --> CHG["TP4056 charger module, USB-C input"]
    CHG --> SW["Hidden switch on the bottom of the robot"]
    SW --> DIV["Divider 100k and 100k, 100 nF capacitor"]
    DIV --> ADC["GPIO 1"]
    SW --> BOOST["Boost converter 5 V, 3 A"]
    BOOST --> CAP["Capacitor 470-1000 uF and 100 nF"]
    CAP --> SERVO["PCA9685 V+, six servos"]
    BOOST --> DRV["DRV8833 VM, two motors"]
    BOOST --> AMP["MAX98357A VIN"]
    BOOST --> RADAR["LD2410C VCC"]
    BOOST --> DIODE["Schottky diode SS34"]
    DIODE --> PIN5["5V pin of the board"]
    PIN5 --> LDO["Board regulator, 3V3 rail"]
    LDO --> LOGIC["Display, MPU6050, VL53L0X, PCA9685 VCC, three TCRT5000, MAX4466, buzzer, DRV8833 nSLEEP"]
```

| Node | How to connect |
|---|---|
| TP4056 module | The battery goes to pads B+ and B-. The load is taken from pads OUT+ and OUT-. |
| Switch | Sits in the positive wire between OUT+ and the converter input. |
| Divider | Connects after the switch. With the power off there is no voltage on GPIO 1. |
| Converter | Before you connect a load, check the output with a multimeter: 5.0-5.2 V. |
| 470-1000 uF capacitor | Goes right at the V+ and GND terminals of the PCA9685. A 100 nF capacitor sits next to it. |
| Schottky diode | Anode to the 5 V rail, cathode to the 5V pin of the board. With the diode you can connect the USB cable while the battery is on. |
| Ground | Common for all modules. Separate wires run from the converter minus to the PCA9685, to the DRV8833 and to the board. |

Servos and motors are powered from the 5 V rail of the converter. Do not power them from the 5V pin of the board: six servos starting together draw a current that a USB port cannot supply, and the controller resets.

Charging works with the robot switched on and switched off. The TP4056 module never lifts the battery voltage above 4.20 V, so the firmware detects the charger by the voltage rising: 0.04 V within two minutes while the wheels are idle. The second sign is a voltage above the `VBAT_CHARGING` threshold.

| Threshold in `src/config.h` | Value | What the firmware does |
|---|---|---|
| `VBAT_LOW` | 3.50 V | Sleepy face, complaints, no pranks. |
| `VBAT_CRITICAL` | 3.35 V | Says goodbye and goes to deep sleep 10 seconds later. |
| `VBAT_CHARGING` | 4.18 V | Decides that a charger is connected. |
| `VBAT_ABSENT` | 2.5 V | Below this voltage it decides that no battery is connected. There is no low battery reaction and no deep sleep in this case. |

The firmware computes the charge percentage from a table in `src/hal/battery.cpp`: 3.3 V gives 0 %, 3.7 V gives 40 %, 4.2 V gives 100 %.

## Signal buses

```mermaid
flowchart LR
    ESP["ESP32-S3-DevKitC-1 N16R8"]
    ESP -->|"I2C, GPIO 8 SDA and GPIO 9 SCL"| I2C["I2C bus"]
    I2C --> IMU["MPU6050, address 0x68"]
    I2C --> TOF["VL53L0X, address 0x29"]
    I2C --> PCA["PCA9685, address 0x40"]
    PCA --> SRV["Six servos, channels 0-5"]
    ESP -->|"SPI, GPIO 40, 41, 42, 39, 38"| TFT["Display ST7735S 128x128"]
    ESP -->|"PWM, GPIO 15, 16, 17, 18"| DRV["DRV8833"]
    DRV --> MOT["Two N20 motors"]
    ESP -->|"ADC, GPIO 4, 5, 6"| CLIFF["Three TCRT5000 sensors"]
    ESP -->|"ADC, GPIO 7"| MIC["MAX4466 microphone"]
    ESP -->|"ADC, GPIO 1"| VBAT["Battery voltage divider"]
    ESP -->|"Touch, GPIO 10, 11, 12"| PADS["Pads: head, back, nose"]
    ESP -->|"PWM, GPIO 2"| BUZ["Transistor and buzzer"]
    ESP -->|"I2S, GPIO 13, 14, 48"| AMP["MAX98357A and speaker"]
    ESP -->|"UART1, GPIO 21 and 47"| RAD["LD2410C radar"]
    ESP -->|"GPIO 0"| BTN["BOOT button"]
```

## Tables by module

In each table the module pin is on the left and the board pin is on the right.

### I2C bus

The MPU6050 sensor, the VL53L0X rangefinder and the PCA9685 board share one bus. The bus frequency is 400 kHz.

| Module pin | Board GPIO | Note |
|---|---|---|
| SDA of each of the three modules | 8 | Keep the bus wires shorter than 15 cm. |
| SCL of each of the three modules | 9 | |

| Module | Address | Power | Note |
|---|---|---|---|
| MPU6050 | 0x68 | VCC to 3V3 | Connect the AD0 pin to GND or leave it free. |
| VL53L0X | 0x29 | VIN to 3V3 | The XSHUT and GPIO1 pins are not used. |
| PCA9685 | 0x40 | VCC to 3V3, V+ to the 5 V rail | The address jumpers are not soldered. Connect the OE pin to GND or leave it free. |

The pull-up resistors are on the modules. You do not need extra ones.

### Display

| Display pin | Board GPIO | Note |
|---|---|---|
| SCK, also SCL or CLK | 40 | Frequency 40 MHz. If the picture tears, lower `TFT_SPI_HZ` to 27000000. |
| MOSI, also SDA or DIN | 41 | |
| CS | 42 | |
| DC, also A0 | 39 | |
| RST, also RES | 38 | |
| BL, also LED | 3V3 | The backlight is always on. The firmware draws a switched-off screen in black. |
| VCC | 3V3 | |
| GND | GND | |

### Motors and DRV8833

Full only.

| DRV8833 pin | Goes to | Note |
|---|---|---|
| AIN1 | GPIO 15 | Left motor. |
| AIN2 | GPIO 16 | Left motor. |
| BIN1 | GPIO 17 | Right motor. |
| BIN2 | GPIO 18 | Right motor. |
| AOUT1 and AOUT2 | Left motor | If the motor turns backwards, swap its wires or set `MOTOR_LEFT_INVERT 1`. |
| BOUT1 and BOUT2 | Right motor | Same with `MOTOR_RIGHT_INVERT`. |
| VM | 5 V rail | Do not power it from the 5V pin of the board. |
| nSLEEP, also EEP | 3V3 | |
| GND | GND | |

Motor PWM: 20 kHz, 8 bits. The wheels are 30-40 mm in diameter, with a ball caster at the rear.

### TCRT5000 cliff sensors

Full only.

| Sensor | Module pin | Board GPIO | Position |
|---|---|---|---|
| FL | A0 | 4 | Front left corner. At least 25 mm ahead of the point where the wheel touches the desk and 5-10 mm outboard of the outer face of the wheel. |
| FR | A0 | 5 | Front right corner, next to the paw. The same distances. |
| REAR | A0 | 6 | Rear centre. At least 25 mm behind the point where the ball caster touches the desk. |

The distances are calculated. Up to 50 ms pass between the sensor firing and the wheels stopping, and at full speed the robot travels 6 mm in that time. Another 5-10 mm go to braking and to the width of the sensor spot. A sensor that sits right at the wheel or right at the caster sees the edge when the wheel is already over it. The outboard offset matters when the robot drives along the edge: without it the right wheel reaches the edge before the FR sensor does. The minimum distances are `CLIFF_SENSOR_LEAD_MM` and `CLIFF_SENSOR_OUTBOARD_MM`.

The calculation assumes the speed of 12 cm/s from `MOTION_CM_PER_S`. An N20 motor with a 1:100 gearbox and a 34 mm wheel does about 20 cm/s at 5 V. Measure the real speed as described in the section "Distance calibration" of [first-boot.md](first-boot.md). If it is above 12 cm/s, increase the distances in the same proportion.

Power for each module: VCC to 3V3, GND to GND. The D0 pin stays free.

The modules are powered from 3V3. When powered from 5 V, the voltage on the A0 output reaches 5 V, and the ESP32-S3 inputs are rated for 3.3 V.

The sensors look down from a height of 3-8 mm above the desk. Reflection from the desk lowers the reading, a void under the sensor raises it. When all three sensors see a void and the robot is not falling, the firmware decides that the robot was lifted. If the robot stands still like this for 5 seconds, the firmware decides that the sensors are wrong: it stops treating the robot as lifted, but keeps the wheels blocked.

The firmware picks the thresholds after power-on, once the robot stands on the desk. It rejects a reading above the desk that is higher than 3000: such a sensor reports an edge, and the robot does not drive in its direction.

### MAX4466 microphone

| Module pin | Goes to |
|---|---|
| OUT | GPIO 7 |
| VCC | 3V3 |
| GND | GND |

The gain is set with the trimmer on the microphone board. The procedure is in [first-boot.md](first-boot.md).

### Battery voltage divider

| From | Through | To |
|---|---|---|
| Battery plus after the switch | 100 kOhm resistor | GPIO 1 |
| GPIO 1 | 100 kOhm resistor | GND |
| GPIO 1 | 100 nF capacitor | GND |

The divider halves the voltage. The ratio is `VBAT_DIVIDER`.

### Touch pads

| Pad | Board GPIO | Touch channel |
|---|---|---|
| Head | 10 | T10 |
| Back | 11 | T11 |
| Nose | 12 | T12 |

Cut each pad from copper tape and stick it to the inside of the enclosure. One wire runs from each pad to the board. No resistors or pull-ups are needed. Keep the wire short and route it away from the motor and servo wires: the wire itself is sensitive to touch and noise.

### Buzzer

| From | To |
|---|---|
| GPIO 2 | Through a 1 kOhm resistor to the base of the NPN transistor. |
| Transistor emitter | GND |
| Transistor collector | Buzzer minus. |
| Buzzer plus | 3V3. For more volume you can use the 5 V rail. |

If the buzzer is electromagnetic, put a diode in parallel with it, cathode to the supply plus.

### MAX98357A amplifier and speaker

| Amplifier pin | Goes to | Note |
|---|---|---|
| BCLK | GPIO 13 | |
| LRC, also WS | GPIO 14 | |
| DIN | GPIO 48 | |
| VIN | 5 V rail | The amplifier also works from 3V3, but quieter. |
| GND | GND | |
| GAIN | Free or GND | A free pin gives 9 dB of gain, a pin connected to GND gives 12 dB. |
| SD | Free | The amplifier is enabled. |
| Output plus and minus | Speaker, 4-8 Ohm, 2-3 W | |

Sound file format: 16 kHz, mono, 16-bit PCM. The speaker volume is set in the web panel.

### LD2410C radar

| Radar pin | Goes to | Note |
|---|---|---|
| TX | GPIO 21 | This is the RX input of the board. |
| RX | GPIO 47 | This is the TX output of the board. |
| VCC | 5 V rail | The radar needs 5 V. Its logic levels are 3.3 V. |
| GND | GND | |
| OUT | Free | |

The baud rate is 256000, the factory setting of the radar. The radar reports the distance to a person. It does not report the angle.

### Fake power button

The button is BOOT on the board, on GPIO 0. If the board is hidden inside the enclosure, put a remote momentary button between GPIO 0 and GND. The board already has a pull-up.

The firmware reads the button only after boot. You can still flash the board with the same button, see [flashing.md](flashing.md).

### Servos on the PCA9685

| PCA9685 channel | Servo | Limits in `src/config.h`, degrees |
|---|---|---|
| 0 | Head pan | `SRV_HEAD_CENTER 90`, `SRV_HEAD_RANGE 70` |
| 1 | Paw, front right | `SRV_PAW_RETRACTED 20`, `SRV_PAW_EXTENDED 150` |
| 2 | Jaw | `SRV_JAW_CLOSED 80`, `SRV_JAW_OPEN 130` |
| 3 | Left ear | `SRV_EAR_DOWN 40`, `SRV_EAR_UP 130` |
| 4 | Right ear | Same as the left ear. |
| 5 | Tail | `SRV_TAIL_CENTER 90`, `SRV_TAIL_RANGE 50` |

Pulse frequency 50 Hz, pulse length 500-2500 us. After 4 seconds without movement the firmware removes the signal from the servos: they stop buzzing and draw no current. The time is `SERVO_RELAX_AFTER_MS`.

Tune the limits to your mechanics before the first paw swing. The procedure is in [first-boot.md](first-boot.md).

## Switching modules off in deep sleep

In deep sleep the controller draws microamps, while modules without a switch keep running. The radar, the rangefinder, the LEDs of the cliff sensors and the display backlight together draw tens of milliamps and drain the battery in a few days. The firmware cuts the power of the modules with a signal on GPIO 3.

| Signal | Level | When |
|---|---|---|
| `PIN_PERIPH_EN`, GPIO 3 | High | The robot is running, modules are powered. |
| `PIN_PERIPH_EN`, GPIO 3 | Low | Deep sleep and reset, modules are unpowered. |

You need two high-side load switches with an active-high enable input. One wire from GPIO 3 drives both.

| Switch | What it feeds | Current |
|---|---|---|
| 5 V rail switch | PCA9685 and servos, DRV8833, MAX98357A, LD2410C | 3 A or more |
| 3.3 V rail switch | MPU6050, VL53L0X, TCRT5000, MAX4466, display | 0.3 A or more |

The ESP32-S3 board is powered past the switches: from the boost converter through the Schottky diode to the 5V pin. Put a 100 k resistor between GPIO 3 and ground. It keeps the switches closed while the controller is in reset.

After the rails come up the firmware waits 150 ms and only then talks to the modules. The time is set by `PERIPH_POWER_UP_MS` in `src/config.h`.

Without the switches the robot works as before: GPIO 3 stays unconnected and the modules are always powered. Deep sleep in such a build saves only the controller's own current.

## Unconnected inputs

An analog input without a signal gives random readings. Firmware version 0.1.0 takes them for events. If a module is missing, connect its input to ground with a jumper.

| Input | Missing module | Jumper to | What happens without the jumper |
|---|---|---|---|
| GPIO 1 | Battery with divider | GND | A floating input may read a voltage between 2.5 and 3.35 V. The firmware takes it for an empty battery, says goodbye and goes to deep sleep. With the jumper the panel shows «нет батареи» (no battery). |
| GPIO 4, 5, 6 | Cliff sensors | GND | Full only: the calibration fails, the wheels are blocked. The robot may decide that it was lifted: angry face and a beep every 2 seconds for 30 seconds. In Lite these inputs are not read. |
| GPIO 7 | Microphone | GND | Noise may pass for claps and shouting. |

You need the jumper on GPIO 1 until the divider is soldered. Remove it before you connect the divider. With the divider in place you do not need the jumper: with the battery switched off the lower resistor pulls the input to ground, and the panel shows «нет батареи».

## Pins you must not use

| Pins | Used by |
|---|---|
| GPIO 26-37 | Flash and PSRAM of the N16R8 module. |
| GPIO 19 and 20 | Native USB: flashing and log. |
| GPIO 43 and 44 | UART0. |
| GPIO 45, 46 | Strapping pins that select the boot mode of the chip. GPIO 3 from the same group carries the `PIN_PERIPH_EN` signal. |
| GPIO 0 | Also selects the boot mode. Used by the BOOT button. |

Analog inputs GPIO 11-14 belong to ADC2 and do not work while Wi-Fi is on. All analog sensors of the robot are on GPIO 1-10.

After you wire a Full robot from the tables, no free pins are left on the board. In Lite GPIO 4, 5, 6, 15, 16, 17, 18 are free.

The ESP32-S3-DevKitC-1 board has an RGB LED. According to the Espressif documentation, it is connected to GPIO 48 on board version 1.0 and to GPIO 38 on board version 1.1. The robot uses both pins, so the LED may light up in a random colour. The LED only listens to the line. It does not change the signal for the amplifier or the display.

## Placement in the enclosure

The firmware uses these directions: the x axis points forward, the y axis to the left, the z axis up. Heading 0 degrees is the position of the robot at power-on: it faces the owner. The heading grows when the robot turns clockwise, seen from above.

| Part | Position | Why |
|---|---|---|
| Paw | Front right, swings outward to the right. | The robot drives along the desk edge with the edge on its right and pushes the object over the edge. In the `SRV_PAW_EXTENDED` position the paw tip reaches past the wheel and past the field of view of the rangefinder. |
| Cliff sensors FL and FR | Under the front corners, at least 25 mm ahead of the wheels and 5-10 mm outboard of them, looking down. | The `GoToEdge` maneuver drives forward until a front sensor sees a void, then backs off by 2 cm. If the sensor sits closer to the wheel, the wheel leaves the desk before the robot stops. |
| Cliff sensor REAR | Rear centre, at least 25 mm behind the ball caster, looking down. | Protects when driving backwards and takes part in lift detection. |
| VL53L0X rangefinder | Front centre, at paw height, looking forward horizontally. | Sees a mug closer than 110 mm, a face closer than 150 mm and a hand closer than 200 mm. |
| Radar | At the front behind plastic, antenna towards the owner. | Metal in front of the antenna interferes: do not put the radar behind the display frame or behind the battery. |
| MPU6050 board | Lies flat. The X arrow on the board points forward, the Y arrow to the left. | This way the sensor axes match the robot axes. |
| Touch pads | Head on top, back behind the head, nose at the front under the screen. | The copper tape is stuck to the inside of the enclosure. |
| Display | At the front, tilted slightly up towards the face of the owner. | |
| Microphone | On top or at the front, in foam, facing a hole in the enclosure. | Away from the speaker, the buzzer and the motors. |
| Speaker | At the bottom or at the rear, behind a grille of holes. | |
| Battery | At the bottom of the enclosure. | With a low centre of gravity the robot does not tip over when the paw swings or when the nose hangs over the desk edge. |
| Hidden switch | On the bottom. | The hand of the owner finds only the fake button on top. |
| USB connector of the board | Reachable through a hole in the enclosure. | Without access to the connector the firmware can be updated only over Wi-Fi. |

## Common mistakes

1. Servos or motors are powered from the 5V pin of the board. The controller resets on every movement.
2. The modules have no common ground. Sensors give random readings, servos twitch.
3. A TCRT5000 sensor is powered from 5 V. Up to 5 V reaches a board input rated for 3.3 V.
4. The D0 output of a TCRT5000 sensor is connected. The firmware needs the analog output A0.
5. An active buzzer was bought. It beeps in one tone and does not play melodies.
6. The radar TX and RX are swapped. The radar TX pin goes to GPIO 21, the RX pin to GPIO 47.
7. The radar is powered from 3V3. It needs 5 V.
8. VCC and V+ are swapped on the PCA9685. VCC powers the logic from 3V3, V+ powers the servos from the 5 V rail.
9. The BL pin of the display is not connected. The screen stays dark.
10. The battery divider is connected before the switch. A switched-off board gets voltage on GPIO 1.
11. The 5 V rail is connected to the 5V pin of the board without a diode. When USB is connected, two power sources work against each other.
12. The I2C wires are longer than 15 cm or run along the motor wires. Sensors drop off the bus.
13. The touch pad wires lie next to the motor wires. The pads trigger while driving.
14. The MPU6050 board is mounted sideways or upside down. The robot decides that it is flipped or mixes up directions.
15. The USB cable has no data lines. The computer does not see the board.
16. An analog sensor is connected to GPIO 11-14. The input does not work while Wi-Fi is on.
17. A cliff sensor sits right next to a wheel or to the ball caster. The robot cannot stop in time and drives off the desk.
