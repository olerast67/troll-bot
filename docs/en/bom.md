# What to buy

[Русская версия](../bom.md)

The robot is built from ready-made modules connected with wires. Pin numbers are in `src/config.h`. The connections are described in [wiring.md](wiring.md).

The firmware is written and compiles. The first robot is being assembled. The project has not run on hardware yet, so this list is based on the code and the wiring scheme. There are no prices in the list because they depend on the seller.

The firmware is designed to work with an incomplete set. If a module does not answer, the firmware logs it once and works with what is connected. The "Without it" column says what you lose.

## Two versions

The robot is built in two versions on the same board. Lite stays in place: it has no wheels, cliff sensors, paw, jaw or tail. Full drives along the desk. The firmware for each version is built by its own environment, see [flashing.md](flashing.md).

| Module | Lite | Full |
|---|---|---|
| ESP32-S3-DevKitC-1 N16R8 board | 1 | 1 |
| ST7735S 128x128 display | 1 | 1 |
| MPU6050 sensor | 1 | 1 |
| Buzzer, transistor, 1 kOhm resistor | 1 | 1 |
| Copper tape for three pads | 3 | 3 |
| PCA9685 board | 1 | 1 |
| SG90 or MG90S servos | 3: head, left ear, right ear | 6: head, paw, jaw, two ears, tail |
| VL53L0X rangefinder | 1 | 1 |
| MAX4466 microphone | 1 | 1 |
| MAX98357A amplifier and speaker | 1 | 1 |
| HLK-LD2410C radar | 1 | 1 |
| N20 motors, DRV8833 driver, wheels, ball caster | None | 2, 1, 2, 1 |
| TCRT5000 cliff sensors | None | 3 |
| Power parts | The same | The same |

In Lite the MPU6050 detects that the robot was lifted; the cliff sensors are not needed for it. Channels 1, 2 and 5 of the PCA9685 stay empty in Lite, the firmware writes nothing to them.

## Required modules

| Module | Qty | What it is for | Without it | What to check when buying |
|---|---|---|---|---|
| ESP32-S3-DevKitC-1 N16R8 board | 1 | Controller and Wi-Fi. The BOOT button is the fake power button. | No robot. | The metal shield of the module is marked `N16R8`: 16 MB of flash and 8 MB of PSRAM. The firmware and `partitions.csv` are built for this size. N8R2 and N8R8 boards do not fit unless you edit the build files. The board has two USB connectors. |
| 1.44 inch TFT display, ST7735S, 128x128, SPI | 1 | The face of the robot. | The robot works without a face. | 1.44 inch diagonal, 128x128 resolution, eight pins: GND, VCC, SCL, SDA, RES, DC, CS, BL. A 1.8 inch 128x160 display does not fit. |
| MPU6050 sensor, GY-521 board | 1 | Fall, shake, flip, heading from the gyroscope. | No reaction to falls, shakes and flips. Turns on wheels are done by time. | Pins VCC, GND, SCL, SDA. The board has X and Y axis arrows printed on it. You need them when you mount the board. |
| Passive buzzer | 1 | Beeps, and the fallback for every sound. | With no buzzer and no speaker the robot is silent. | You need a passive buzzer, without a built-in oscillator. A passive buzzer shows a circuit board on the bottom, an active one is sealed with compound. An active buzzer beeps by itself from a battery, a passive one only clicks. |
| NPN transistor: S8050, 2N2222 or BC337 | 1 | Switch for the buzzer. | The buzzer does not work. | Any of the three fits. |
| 1 kOhm resistor | 1 | Limits the base current of the transistor. | The buzzer does not work. | |
| Copper tape with adhesive | 3 pads | Touch pads on the head, back and nose. A touch on the head wakes the robot from deep sleep. | No reaction to petting. The robot leaves deep sleep on the RESET button or by itself when the radar sees a person. | One wire goes to each pad. The adhesive layer of the tape may be non-conductive: solder the wire to the copper itself. |
| Power parts | | Listed in the "Power" section. | | |

You can use a 1.5 inch OLED on SSD1351 with the same 128x128 resolution in place of the TFT. For it, replace the flag `-DTROLL_PANEL_ST7735=1` in `platformio.ini` with `-DTROLL_PANEL_SSD1351=1`.

## Optional modules

| Module | Qty | What it is for | Without it | What to check when buying |
|---|---|---|---|---|
| PCA9685 board, 16 channels | 1 | Drives six servos over I2C. | No head, paw, jaw, ears or tail. The face on the screen remains. | Default address 0x40: the address jumpers are not soldered. There is a V+ terminal block for servo power. |
| SG90 or MG90S servos | 6 in Full, 3 in Lite | Head pan, paw, jaw, two ears, tail. In Lite only the head and the ears. | Same. | Take an MG90S with metal gears for the paw: the paw pushes objects. |
| N20 gear motors, 6 V, gear ratio from 1:100 to 1:150 | 2, Full only | Wheels. | No driving pranks: `cat_mug`, `edge_peek`, `sneak`. `phone_vib` and `dodge` switch to the head and the ears. On Full without motors clear the wheels checkbox («Колёса»); on Lite it is hidden. | Both motors with the same gear ratio. |
| DRV8833 motor driver | 1, Full only | Drives two motors. | The wheels do not work. | You need a DRV8833. An L298N does not fit: it drops about 2 V on its switches, and too little is left for the motors from the 5 V rail. |
| Wheels, 30-40 mm, for the N20 shaft | 2, Full only | Drive train. | | Bore for a 3 mm shaft with a flat. |
| Ball caster | 1, Full only | Third support point at the rear. | | |
| TCRT5000 sensors on a board | 3, Full only | See the desk edge and detect that the robot was lifted. | Required with wheels: without them the robot drives off the desk. In Lite the MPU6050 detects a lift. | The module must have an analog output A0. A module with three pins and a single D0 output does not fit. |
| VL53L0X rangefinder | 1 | Sees an object in front of the paw, a hand and a face leaning in. | `cat_mug` does not find the mug, `dodge` does not trigger, `play_dead` scares only on touch. | You need a VL53L0X. A VL53L1X needs a different library. |
| MAX4466 microphone | 1 | Claps, shouting, speech, silence in the room. | No `echo` and `mimic`, no reaction to shouting and claps. | The board has a gain trimmer. |
| MAX98357A amplifier | 1 | Plays wav sounds. | The buzzer plays all sounds. | Pins LRC, BCLK, DIN, GAIN, SD, GND, VIN. |
| Speaker, 4-8 Ohm, 2-3 W | 1 | Connects to the amplifier. | Same. | |
| HLK-LD2410C radar | 1 | Sees a person in the room and the distance to them, even when the person sits still. | The robot treats the owner as present if there was a touch or a sound in the last 5 minutes. | You need the version with the letter C: it has 2.54 mm pin pitch for ordinary wires. The LD2410 and LD2410B have 1.27 mm pitch and need an adapter cable. |
| Momentary push button | 1 | Remote fake power button, if the board is hidden inside the enclosure. | The BOOT button on the board works. | |

If you have no MAX98357A amplifier, do not upload the sounds to the robot. The firmware cannot check whether the amplifier is connected. When a wav file is in memory, the firmware sends it to the amplifier, and the buzzer stays silent for that sound.

If an analog sensor is missing, its input on the board has no signal and picks up noise. What to do with such inputs is described in the "Unconnected inputs" section of [wiring.md](wiring.md).

## Power

Servos and motors draw a high current at start. The USB connector and the 5V pin of the board cannot supply it: the voltage sags and the controller resets. The robot has a separate 5 V rail for them from a boost converter.

| Part | Qty | What it is for | What to check when buying |
|---|---|---|---|
| LiPo 1S battery, 3.7 V | 1 | Power source. The project scheme assumes a capacity of 2000-3000 mAh. | A battery with a protection board and wires or a JST connector. Do not take a bare 18650 cell without tabs: you must not solder to it. |
| TP4056 charger module with protection | 1 | Charges the battery from USB. | The module has three chips: TP4056, DW01 and 8205. Pads B+ and B- go to the battery, OUT+ and OUT- to the load. |
| Boost converter, 3.7 V to 5 V, 3 A | 1 | 5 V rail for the servos, motors, amplifier, radar and the board. | The 3 A must be the output current when powered from a single cell. Sellers often state the switch current, which is higher than the output current. |
| Electrolytic capacitor, 470-1000 uF, 10 V or more | 1 | Goes at the V+ terminals of the PCA9685 and smooths the servo start current. | |
| Ceramic capacitor, 100 nF | 2 | One next to the electrolytic capacitor, one on the voltage divider. | |
| Electrolytic capacitor, 220 uF | 1 | At the VM pin of the DRV8833. Optional. | |
| Schottky diode, SS34 or similar | 1 | Sits between the 5 V rail and the 5V pin of the board. With it you can connect USB while the battery is on. | |
| 100 kOhm resistor | 2 | Battery voltage divider for GPIO 1. | Two identical resistors. |
| High-side load switch for 5 V, 3 A or more, active-high enable | 1 | Cuts the 5 V rail in deep sleep. Optional. | The enable input works from 3.3 V. |
| High-side load switch for 3.3 V, 0.3 A or more | 1 | Cuts the sensors and the display in deep sleep. Optional. | Same. |
| 100 k resistor | 1 | Pull-down on GPIO 3. | |
| Slide switch | 1 | Hidden power switch. | Rated for 3 A or more. |

The hidden switch sits in the battery line and is placed on the bottom of the robot. The button on top is fake: the `no_off` prank is built on it.

Loose lithium batteries cannot be sent by post. A battery installed inside an assembled device can. An assembled robot from the author arrives with a battery, a kit of parts would arrive without one. For your own build, buy the battery in a local shop.

LiPo handling rules: take a battery with a protection board, do not charge it unattended, do not puncture or bend it.

## Enclosure

There are no enclosure models in the repository yet. The `hardware/` folder is reserved for board schematics and printable models. Enclosure requirements for your own build are in the "Placement in the enclosure" section of [wiring.md](wiring.md). The touch pads work through plastic up to 2 mm thick.

## Consumables

| What | What for |
|---|---|
| Solderless breadboard | First assembly and testing modules one by one. |
| Wires with Dupont connectors | Signal connections. |
| Wire, 0.3-0.5 mm² cross-section | 5 V power lines and ground. |
| Solder and flux | Soldering pin headers to modules and wires to pads. |
| Heat-shrink tubing | Insulating solder joints. |
| Double-sided tape or hot glue | Fixing modules in the enclosure. |
| A piece of foam | The microphone sits in foam so that it hears the motors less. |
| USB cable with data lines | Flashing. A charge-only cable does not fit: the computer does not see the board. |

## Tools

| Tool | What for |
|---|---|
| Soldering iron | Module pin headers and power wires. |
| Multimeter | Checking for shorts, converter voltage and battery voltage. |
| Side cutters and a wire stripper | Preparing wires. |
| Small Phillips screwdriver | PCA9685 terminal blocks and the microphone trimmer. |
| Windows computer with a USB port | Building and flashing, described in [flashing.md](flashing.md). |
