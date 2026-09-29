# If it does not work

[Русская версия](../troubleshooting.md)

The tables are based on the firmware code and the wiring scheme. The project has not run on hardware yet, so the list will grow after the first builds.

First open the log with `pio device monitor` and the Sensors tab («Датчики») in the web panel. The firmware writes a log line about every module that did not answer. The log messages in the tables are shown as they look in the terminal.

The web panel and its messages are in Russian. The tables give the text on the screen in «quotes» and its meaning in English.

Build and upload errors are covered at the end of [flashing.md](flashing.md).

## Board and boot

| What you see | Cause | What to do |
|---|---|---|
| About 20 seconds after power-on the robot yawns, the screen goes dark and the USB port disappears. | The firmware sees a voltage between 2.5 and 3.35 V on GPIO 1 and decides that the battery is empty. This happens with an empty battery and with a floating input. | Charge the battery. When you work without the divider, put a jumper between GPIO 1 and GND. With a battery, check the divider. |
| The board restarts in a loop, the log has `Brownout detector was triggered`. | The supply sags. | Check that the servos and motors are powered from the 5 V rail of the converter. Check the capacitor at the PCA9685. |
| After a press of `RESET` the screen is dark and there is no log. | The `BOOT` button was pressed at the moment of reset, and the board waits for an upload. | Release `BOOT` and press `RESET` once more. |
| The log has `face: sprite allocation failed`. | The firmware did not have enough memory for the face frame. | Check the marking of the board: the firmware is built for N16R8 with 8 MB of PSRAM. |
| The log has `LittleFS mount failed`. | The file system partition is empty or damaged. | Run `pio run -t uploadfs`. Until then the buzzer plays the sounds. |

## Power

| What you see | Cause | What to do |
|---|---|---|
| The robot restarts when the paw moves or the motors start. | The servos or motors are powered from the 5V pin of the board, or there is no capacitor. | Move them to the 5 V rail. Put 470-1000 uF at the V+ terminals of the PCA9685. |
| The robot works from USB but not from the battery. | The switch, the converter or the diode. | Measure the voltage at the converter output: 5.0-5.2 V. Check the Schottky diode: anode on the 5 V rail, cathode on the 5V pin. |
| The charge percentage does not match the multimeter. | The divider resistors have different values. | Use two identical 100 kOhm resistors. The divider ratio is set in `VBAT_DIVIDER`. |
| The robot does not notice the charger. | The firmware waits for the voltage to rise by 0.04 V within two minutes. The robot was switched on while already charging, it drove recently, or the charge current is small. | Wait two minutes after the wheels stop. Unplug the charger for a minute and plug it in again. The thresholds are at the top of `src/hal/battery.cpp`. |
| The charger cable is plugged in, but the word «зарядка» (charging) has disappeared. | The battery is full, the voltage has stopped rising. | Nothing to do. |
| The battery row says «нет батареи» (no battery). | GPIO 1 reads less than 2.5 V: the battery switch is off, the divider is not soldered or the robot runs from USB. | Turn the switch on. Check the divider. When running from USB this is expected. |
| Right after power-on the face is sleepy, with the caption «Батарея садится» (battery is low). | The voltage is below 3.50 V. | Charge the battery. |

## Display

| What you see | Cause | What to do |
|---|---|---|
| The screen is dark, the log has `face: 128x128 ready`. | The backlight is not connected or wires are swapped. | The BL pin goes to 3V3. Compare the other pins with [wiring.md](wiring.md). |
| A strip of garbage along an edge. | This batch of displays has a different picture offset. | Change `cfg.offset_x` and `cfg.offset_y` in `src/hal/display_config.h`. |
| The colours look like a negative. | A display batch with inversion. | Set `cfg.invert = true`. |
| Red and blue are swapped. | A different colour order. | Set `cfg.rgb_order = true`. |
| The picture tears. | Long wires at 40 MHz. | Shorten the wires. Lower `TFT_SPI_HZ` to 27000000. |
| The picture is upside down. | The display is mounted upside down in the enclosure. | Change `TFT_ROTATION` in `src/config.h`. |
| A white screen or noise in place of the face. | The display has a different controller, or DC and RST are swapped. | Check the wires. The firmware works with ST7735S and SSD1351. |

## Wi-Fi and panel

| What you see | Cause | What to do |
|---|---|---|
| The network `TROLL-xxxx` is not in the list. | The robot is connected to the home network and has switched off its access point, or it is asleep. | Open `http://troll.local` from the home network. Wake the robot with a touch or the `RESET` button. |
| The address `192.168.4.1` does not open. | The phone left the network without internet and went to mobile data. | Turn off mobile data and connect to `TROLL-xxxx` again. Type the address with `http://`. |
| The address `troll.local` does not open. | The device cannot resolve `.local` names, or the name of the robot was changed. | Use the address from the log or from the device list of the router. |
| The robot does not connect to the home network. | A mistake in the password, or the network works only on 5 GHz. | After 30 seconds the robot starts `TROLL-xxxx`. Connect to it and enter the network data again. |
| The home network disappeared while the robot was running, and there is no `TROLL-xxxx` network. | After a successful connection the robot does not start the access point by itself. | Hold the fake button for one and a half seconds or restart the robot. |
| The panel or the access point does not accept the password. | Every robot has its own password. The old password `trolltroll` does not work. | The login is `troll`. The robot shows the password on the screen when it starts the access point and prints it in the log in the line `settings: device password`. |
| Your own script gets the answer 403. | The request has no `X-Troll: 1` header. | Add the header to every request other than GET. Examples are in [web-panel.md](web-panel.md). |
| The Save button («Сохранить») is disabled. | The settings did not load from the robot. | Open the Settings tab once more. |
| The panel says «Нет связи с роботом» (no connection to the robot). | The robot restarted, fell asleep or left the Wi-Fi range. | Wait 10 seconds. Check the panel header and the power of the robot. |
| The header says «Время неизвестно» (time unknown). | No internet access. | Quiet hours do not work until the robot gets the time. Check the home network. |

## Cliff sensors

| What you see | Cause | What to do |
|---|---|---|
| The robot stands on the desk, but the face is angry and a beep sounds every 2 seconds. | All three sensors see a void, and the firmware decides that the robot was lifted. After 5 seconds without movement it drops this state by itself, and the beeping ends after 30 seconds at the latest. | Click «Откалибровать край» (calibrate edge). Check the sensor height: 3-8 mm above the desk. If there are no sensors, connect GPIO 4, 5 and 6 to GND. |
| The row «Порог края сейчас» (edge threshold now) says «нет» (none), the robot does not drive. | The calibration was rejected: the reading above the desk is higher than 3000. The robot was calibrated in the hand, over the edge or on a black surface. | Put the robot on the desk and click «Откалибровать край». For a dark desk see the section about a black desk in [first-boot.md](first-boot.md). |
| The row «Последняя калибровка» (last calibration) says «отказ» (refused). | The calibration was started while the robot was driving. | Stop the robot and repeat. |
| The robot does not stop at the edge. | The thresholds were computed for another surface, or a sensor sits too close to the wheel. | Clear the wheels checkbox («Колёса»). Calibrate the edge on the working desk. The front sensors sit at least 25 mm ahead of the wheels, the rear one at least 25 mm behind the ball caster. |
| The robot stops in the middle of the desk. | A dark spot, a gap or gloss gives a reading above the threshold. | Look at the readings on the Sensors tab at this place on the desk. Set the thresholds by hand. |
| The sensor reading does not change above a void. | The D0 output is connected. | Connect the A0 output. |
| The reading is always near 4095. | A black desk, glass, or the sensor is too high. | See the "Black or glossy desk" section in [first-boot.md](first-boot.md). |

## Touch pads

| What you see | Cause | What to do |
|---|---|---|
| A pad triggers by itself. | The pad wire picks up noise, or the threshold is low. | Shorten the wire, move it away from the motors. Raise «Касание, % от покоя» (touch, % of rest) and restart the robot. |
| A pad does not feel a finger. | A thick enclosure or a high threshold. | Lower «Касание, % от покоя». A pad works through plastic up to 2 mm. |
| Two pads trigger at once. | The pad wires lie together. | Move the wires apart. |
| The pad reading is 0. | The wire is not connected. | Check the wire and the solder joint on the copper tape. |
| The robot does not wake up on a touch on the head. | The head pad does not work, or the wake threshold is above the signal. | Check the pad on the Sensors tab. In deep sleep the same threshold applies as in the field «Касание, % от покоя» (touch, % of rest). |

## MPU6050 sensor

| What you see | Cause | What to do |
|---|---|---|
| The log has `IMU: no answer at 0x68`. | A wiring mistake, or the AD0 pin is pulled up and the address became 0x69. | Check SDA, SCL, VCC, GND. Connect AD0 to GND. |
| The log has `WHO_AM_I` with a number other than 0x68. | The board has a clone of the chip. | The firmware keeps working with it. Check the readings on the Sensors tab. |
| The robot flails and beeps on a level desk. | The sensor board is upside down, acceleration on z is negative. | Flip the board. On the desk z must be about 1. |
| The head looks past the owner. | The robot did not face the owner at power-on, or the heading has drifted. | Click «Хозяин прямо передо мной» (the owner is right in front of me). |
| The heading drifts while the robot stands. | The robot was moved in the first second after power-on. | Restart the robot and do not touch it during boot. |
| The robot takes offence for no reason. | The sensor is mounted loosely and picks up vibration. | Fix the board rigidly. The shake and bump thresholds are `IMU_SHAKE_ENERGY` and `IMU_BUMP_G`. |

## VL53L0X rangefinder

| What you see | Cause | What to do |
|---|---|---|
| The log has `ToF: VL53L0X not found at 0x29`. | A wiring mistake. | Check SDA, SCL, the 3V3 supply. |
| Always «пусто» (empty). | The protective film is still on the sensor, or the enclosure covers the sensor. | Remove the film. Make a window in the enclosure in front of the sensor. |
| An object is always seen. | The paw or the edge of the enclosure is in the field of view. | Move the sensor or change `SRV_PAW_RETRACTED`. |
| The robot makes an innocent face when nobody is in front of it. | The firmware takes an object closer than 150 mm for the face of the owner. | Remove the objects in front of the robot. The threshold is `TOF_LEAN_IN_MM`. |
| The log has `ToF: no readings`. | The sensor stopped answering. | The firmware restarts it by itself. If the line repeats, check the I2C wires. |

## LD2410C radar

| What you see | Cause | What to do |
|---|---|---|
| On the Sensors tab the «Радар» row says «нет ответа» (no answer). | TX and RX are swapped, or the radar is powered from 3V3. | The radar TX pin goes to GPIO 21, RX to GPIO 47, supply 5 V. |
| The log has `radar: nothing received since boot`. | Same, or the factory baud rate of the radar was changed. | The firmware expects 256000 baud. |
| The robot falls asleep while the owner is present. | The radar does not see the owner: metal in front of the antenna interferes, or the owner is beyond the radar range. | Remove the metal in front of the radar. Raise «Спать без хозяина через, мин» (sleep without the owner after, min). |
| The `smoke_det` prank is silent all the time. | The owner sits closer than 120 cm. | The threshold is `OWNER_NEAR_CM`. |

## Microphone

| What you see | Cause | What to do |
|---|---|---|
| The envelope is always 0. | The microphone is not connected, or the jumper to GND is still on GPIO 7. | Remove the jumper, check OUT, VCC, GND. |
| The robot does not hear claps. | The gain is low. | Turn the trimmer on the microphone board. The peak of a clap must be above 900. |
| The robot reacts to its own motors and speaker. | The microphone sits next to them. | Move the microphone and seat it in foam. |
| The robot "hears speech" all the time. | The gain is high, or the room is noisy. | Lower the gain. The speech threshold is `MIC_TALK_THRESHOLD`. |

## Sound

| What you see | Cause | What to do |
|---|---|---|
| There is no sound at all. | The sound checkbox («Звук») in the settings is cleared. | Tick the checkbox. |
| There are beeps, but no scream and no laugh. | The wav files are in memory, but the amplifier is not connected. The firmware sends the sound to the amplifier and does not turn the buzzer on. | Connect the amplifier. If there will be none, delete the files from `data/sounds` and run `pio run -t uploadfs`. |
| The buzzer plays all sounds. | The wav files are not uploaded. | Do steps 5 and 8 of [flashing.md](flashing.md). |
| The buzzer beeps in one tone or only clicks. | An active buzzer was bought, or the transistor pins are swapped. | Use a passive buzzer. Check the base, emitter and collector against the scheme. |
| The speaker is quiet. | The amplifier is powered from 3V3, or the volume slider is low. | Connect VIN to the 5 V rail. Raise the volume in the settings. Connect GAIN to GND. |
| The log has `must be PCM 16-bit mono`. | Your own sound file is in another format. | Save the file again: 16 kHz, mono, 16-bit PCM. |

## Servos

| What you see | Cause | What to do |
|---|---|---|
| The log has `servos: PCA9685 not found at 0x40`. | A wiring mistake, or an address jumper is soldered on the board. | Check SDA, SCL, VCC, GND. The address must be 0x40. |
| The PCA9685 is found, the servos do not move. | No power on the V+ terminals, or a servo connector is plugged in backwards. | Measure 5 V on the V+ terminals. The brown servo wire goes to GND. |
| A servo buzzes in an end position. | The limit in `src/config.h` is beyond the mechanical stop. | Reduce the range of this servo. |
| The paw hits the enclosure or the rangefinder. | The paw limits do not fit the enclosure. | Change `SRV_PAW_RETRACTED` and `SRV_PAW_EXTENDED`. |
| The servos go limp after a few seconds. | This is by design: after 4 seconds without movement the firmware removes the signal. | The time is set in `SERVO_RELAX_AFTER_MS`. |
| The head turns away from the owner. | The servo is mounted mirrored, or the heading was not reset. | Click «Хозяин прямо передо мной». If it does not help, flip the servo. |

## Motors

| What you see | Cause | What to do |
|---|---|---|
| The drive buttons answer «Колёса выключены в настройках» (wheels are off in the settings). | The wheels checkbox («Колёса») is cleared. | Tick the checkbox and click Save («Сохранить»). |
| The buttons answer «Еду» (driving), the wheels stand still. | No power on VM, the nSLEEP pin is not connected to 3V3, the robot decides that it was lifted, the cliff sensors are not calibrated, or the sensor data is stale. | Check the driver supply. Look at the rows «Поднят» (lifted) and «Порог края сейчас» (edge threshold now) on the Sensors tab. The line `sensor data is stale` in the log means that the sensors have been silent for more than 60 ms: check the I2C bus. |
| A maneuver stopped after a click on a calibration button. | The calibration occupies the sensors, and the firmware stops the wheels. | Calibrate while the robot stands still. |
| At the edge the robot does not turn on the spot but creeps forward first. | The rear sensor is over the void. The firmware first brings the ball caster back onto the desk. | This is intended. |
| The robot does not drive forward but drives backward. | A front cliff sensor sees a void. | Calibrate the edge. |
| A wheel turns the wrong way. | The motor wires are swapped. | Change `MOTOR_LEFT_INVERT` or `MOTOR_RIGHT_INVERT`. |
| The motors hum and do not start. | The smallest duty is too low. | Raise `MOTOR_MIN_DUTY`. |
| The robot travels more or less than requested. | The speed constant does not fit the motors. | Calibrate `MOTION_CM_PER_S` as described in [first-boot.md](first-boot.md). |
| The `cat_mug` prank ends with a snort every time. | The robot did not find the edge or the object, or the object did not move. | Check step by step: the maneuver «К краю» (to the edge), the rangefinder sees the mug closer than 110 mm, the paw reaches the mug. |

## Bluetooth keyboard

| What you see | Cause | What to do |
|---|---|---|
| The device `Wireless Keyboard` is not in the Bluetooth list. | The pairing window is closed. It lasts 2 minutes. | Click «Разрешить сопряжение 2 мин» (allow pairing for 2 min) and look for the device at once. |
| The computer connects and disconnects at once. | An old pairing is left on the computer. | Remove the device on the computer, click «Забыть сопряжения» (forget pairings) in the panel and pair again. |
| The `capslock` prank does not start. | The toxicity level is below 2, the keyboard is not connected, or the 1 hour cooldown is running. | Check the panel header and the toxicity level. |

## Telegram

| What you see | Cause | What to do |
|---|---|---|
| The test button answers «Telegram не настроен или выключен» (Telegram is not configured or is off). | The checkbox is not ticked, or the token or the Chat ID is empty. | Fill in the fields and click Save («Сохранить»). |
| The test button answers «Нет Wi-Fi» (no Wi-Fi). | The robot is not on the home network. | Connect the robot to the network. |
| The test was sent, no message arrived. The log has `telegram: send failed, HTTP 401`. | Wrong token. | Copy the token from BotFather again. |
| The log has `HTTP 400`. | Wrong Chat ID, or you did not write to the bot first. | Send the bot a message and get the Chat ID by the steps in [first-boot.md](first-boot.md). |

## Behaviour

| What you see | Cause | What to do |
|---|---|---|
| The robot does not prank. | The toxicity level is 0, the honeymoon or quiet hours are running, the robot does not see the owner, the battery is low, or all pranks are on cooldown. | Open the State tab («Состояние») and check the rows «Следующая проказа», «Хозяин рядом», «Тихие часы», «Добрый период» (next prank, owner present, quiet hours, honeymoon). |
| After every restart there are no pranks for 15 minutes. | The honeymoon starts at every power-on. | Lower «Добрый после включения, мин» (nice after power-on, min) or turn film mode on. |
| Film mode is off after a restart. | Film mode is not written to memory. | Tick the checkbox on the Filming tab again. |
| The robot does not hear a clap or a shout right after its own sound. | While the robot plays a sound, drives or moves its servos, and about a second after, the microphone is off. | Wait a second and clap again. |
| A prank in the list is shown pale. | Something blocks it now: the level, the wheels, the keyboard, Telegram, quiet hours or the absence of the owner. | The conditions of each prank are in [pranks.md](pranks.md). |
| The robot makes noise at night. | The time was not received, the time zone is wrong, or film mode is on. | Check the panel header, the time zone field («Часовой пояс») and the checkbox on the Filming tab («Съёмка»). |
| One prank repeats more often than the others. | It has a high weight: it got reactions more often. | The weight is shown as a bar on the Pranks tab («Проказы»). The button «Сбросить обучение» (reset learning) returns all pranks to 0.5. |
| The robot falls asleep although the owner is present. | There is no radar, and there were no touches or sounds for 20 minutes. | Raise «Спать без хозяина через, мин» (sleep without the owner after, min) or install a radar. |
| The robot does not answer, the screen is dark, the panel does not open. | Deep sleep. | Touch the head or press `RESET`. Every 10 minutes the robot listens to the radar by itself and wakes up if a person is in front of it. With an empty battery it checks the charge once an hour. The time is set in the field «Глубокий сон без хозяина через, мин» (deep sleep without the owner after, min). 0 turns deep sleep off. |
| The robot does not react to petting. | It is offended. After a shake it stays offended for 30-90 seconds, after a lift for 30-60 seconds. | Wait. The state is shown on the State tab. |
| A driving prank does not start with the button «Запустить» (run). | The wheels checkbox is cleared. | Tick the checkbox. Calibrate the cliff sensors first. |

## How to report a bug

If the tables did not help, open an issue at `https://github.com/olerast67/troll-bot/issues`. Attach four things.

1. The firmware version. It is shown at the bottom of the Update tab («Обновление») and in the first line of the log.
2. The list of connected modules.
3. The log from power-on to the error. Copy it from the `pio device monitor` window.
4. A step-by-step description: what you did, what the robot did, what you expected.

Before you send it, remove the name of your Wi-Fi network and the line `settings: device password` from the log: it holds the device password. The firmware does not write the Wi-Fi password or the Telegram token to the log.
