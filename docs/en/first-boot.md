# First power-up and calibration

[Русская версия](../first-boot.md)

You bring the robot up in parts: connect one module, check it, take the next one. This way a wiring mistake shows up at once. The wheels are connected last.

The firmware compiles, but has not run on hardware yet. The sensor thresholds and servo limits in `src/config.h` are calculated values, and you will have to tune them to your build. Each section says what to change and where.

The web panel is in Russian. This guide gives the meaning of each label in English and the label on the screen in «quotes».

| Tab on the screen | Meaning |
|---|---|
| «Состояние» | State |
| «Проказы» | Pranks |
| «Съёмка» | Filming |
| «Датчики» | Sensors |
| «Настройки» | Settings |
| «Обновление» | Update |

## Rules for the bring-up

1. Before every change in the wiring, disconnect both the USB cable and the battery switch.
2. Connect one module at a time. After each one, switch the robot on and check the module.
3. Until the motors section, the wheels checkbox («Колёса») in the panel is cleared.
4. Right after power-on put the robot on the desk, facing you, and take your hands off. The firmware waits up to 6 seconds for the robot to stand still. Then it calibrates the gyroscope, the touch pads and the cliff sensors and remembers the direction to the owner. If the robot was not put down in time, the calibration runs at the first rest, and the wheels stay blocked until then.

## Connection order

| Step | What you connect | Robot power source | Where to check |
|---|---|---|---|
| 1 | Board and display | USB | Log and screen |
| 2 | Web panel and Wi-Fi | USB | Browser |
| 3 | MPU6050, VL53L0X, touch pads, cliff sensors, microphone, buzzer | USB | Sensors tab |
| 4 | Battery, charger, converter, divider | Battery | Multimeter and Sensors tab |
| 5 | Radar, amplifier with speaker | Battery | Sensors and Filming tabs |
| 6 | PCA9685 and servos | Battery | Filming tab |
| 7 | DRV8833 and motors | Battery | Filming tab, robot on a stand |

The connection tables for each module are in [wiring.md](wiring.md).

## 1. Board and display

1. Put jumpers on the inputs that have nothing connected yet: GPIO 1, 4, 5, 6 and 7 to GND. The reason is in the "Unconnected inputs" section of [wiring.md](wiring.md).
2. Flash the board as described in [flashing.md](flashing.md).
3. Disconnect the cable and connect the display.
4. Connect the cable and open the log with `pio device monitor`.

During boot the screen shows closed eyes. After the `boot done` line the eyes open, the robot blinks and looks around.

If the picture is shifted, the colours are wrong or the screen is dark, go to the "Display tuning" section.

## 2. Web panel and Wi-Fi

While the robot does not know your home network, it starts its own access point.

1. On a phone or computer, open the list of Wi-Fi networks and find the network `TROLL-xxxx`. The `xxxx` part is four characters from the address of the board.
2. Connect to it. Every robot has its own password of 10 characters. The robot generates it at the first power-up, shows it on the screen for 15 seconds when it starts the access point, and prints it in the log at every boot in the line `settings: device password`.
3. Open `http://192.168.4.1` in the browser. The phone may warn that the network has no internet: stay on it. The browser asks for a login and a password. The login is `troll`, the password is the same as for the access point.
4. Go to the Settings tab («Настройки»).
5. In the toxicity level field («Уровень вредности») choose 0, and clear the wheels checkbox («Колёса»).
6. In the «Wi-Fi» block enter the name and password of your home network. The board works only with 2.4 GHz networks.
7. Click Save («Сохранить»).

The robot connects to the home network. Its access point switches off 2 minutes after the connection if nobody is connected to it.

8. Move the phone or computer back to the home network and open `http://troll.local`.

If `troll.local` does not open, use the address. The address of the robot is printed in the log in the line `wifi: connected to` and is visible in the device list of the router.

If the home network is unavailable for 30 seconds after power-on, the robot starts `TROLL-xxxx` again. The panel is available on both networks.

If the network disappears later, while the robot is running, the robot does not start the access point by itself and retries the connection every 30 seconds. You can start the access point by hand: hold the fake power button for one and a half seconds. The robot starts `TROLL-xxxx` and shows the password on the screen.

The panel, the access point and the update over Wi-Fi are protected by the same device password. The panel works over plain HTTP, so connect the robot only to your own home network.

## 3. Sensors on the 3V3 rail

These modules are powered from 3V3 and work when the robot is powered from USB. Connect them one at a time in this order. Watch the readings on the Sensors tab («Датчики»). It refreshes twice a second.

| Module | Before connecting | Log line | What you see on the Sensors tab |
|---|---|---|---|
| MPU6050 | | `IMU: MPU6050 ready` | Row «Ускорение x / y / z» (acceleration): on the desk z is about 1.00, x and y are about 0. |
| VL53L0X | | `ToF: VL53L0X ready at 0x29` | Row «Дальномер, мм» (rangefinder): «пусто» (empty) while nothing is in front. A palm at 10 cm gives a number near 100 and the mark «предмет» (object). |
| Touch pads | | `touch: baseline` | Row «Касание голова / спина / нос» (touch head / back / nose): three numbers. On a touch the number of that pad grows and an exclamation mark appears next to it. |
| Cliff sensors | Remove the jumpers from GPIO 4, 5, 6. | `cliff FL`, `cliff FR`, `cliff REAR` | Row «Край слева / справа / сзади» (edge left / right / rear): the numbers are small above the desk and grow above a void. |
| Microphone | Remove the jumper from GPIO 7. | `mic: ready on GPIO 7` | Row «Микрофон, огибающая / пик» (microphone, envelope / peak): the numbers grow with speech, a clap gives a spike. |
| Buzzer | | `buzzer on GPIO 2` | On the Filming tab («Съёмка»), in the sounds block («Звуки»), click «Бип» (beep). |

### Checking the MPU6050

1. The robot stands on the desk. Acceleration on z is about 1.00.
2. Lift the nose of the robot. The «Наклон» (pitch) value becomes positive.
3. Turn the robot clockwise, seen from above. The «Направление» (heading) value grows.

If the signs are different, the sensor board is not mounted as described in [wiring.md](wiring.md). Remount it with the X arrow forward and the Y arrow to the left.

### Checking the pads

Each pad must react only to its own touch. If the numbers of the back and nose grow when you touch the head, move the pad wires apart. The threshold and recalibration are described in the "Touch calibration" section.

### Checking the cliff sensors

1. Put the robot on the desk where it will work.
2. On the Sensors tab click «Откалибровать край» (calibrate edge). The result appears in the row «Последняя калибровка» (last calibration), the thresholds in the row «Порог края сейчас» (edge threshold now).
3. Move the robot by hand so that one front corner hangs over the desk edge. The number of that sensor grows and an exclamation mark appears next to it.
4. Repeat for the second front corner and for the rear sensor.

### Tuning the microphone

The firmware compares the envelope with three thresholds from `src/config.h`.

| Threshold | Value | Event |
|---|---|---|
| `MIC_TALK_THRESHOLD` | 250 | Speech. |
| `MIC_LOUD_THRESHOLD` | 600 | Shouting. |
| `MIC_CLAP_THRESHOLD` | 900 | Clap, the peak is compared. |

Speak in a normal voice from about one metre and turn the trimmer on the microphone board until the envelope during speech is above 250. A clap must give a peak above 900. In silence the envelope must be below 250.

## 4. Battery and the 5 V rail

1. Assemble the power circuit by the scheme in [wiring.md](wiring.md), but do not connect a load to the converter yet.
2. Check with a multimeter that there are no shorts between the 5 V rail, the 3V3 rail and ground.
3. Turn on the hidden switch and measure the voltage at the converter output. It must be 5.0-5.2 V.
4. Turn the power off. Remove the jumper from GPIO 1 and connect the divider.
5. Connect the 5 V rail to the 5V pin of the board through the Schottky diode.
6. Turn on the switch. The robot boots from the battery.
7. Open the Sensors tab and compare the «Батарея» (battery) row with the multimeter reading on the battery terminals.
8. Connect a charger to the TP4056 module. Within a minute the word «зарядка» (charging) must appear in the battery row.

The TP4056 module never lifts the battery voltage above 4.20 V. The firmware detects charging by the voltage rising: 0.04 V within two minutes while the wheels are idle. The second sign is a voltage above 4.18 V, this threshold is `VBAT_CHARGING`. After power-on the firmware needs 10 seconds for the first measurements, after driving 40 seconds. When the battery is full and the voltage stops rising, the word «зарядка» disappears although the cable is still plugged in. The rise thresholds are at the top of `src/hal/battery.cpp`.

While no battery is connected or the switch is off, the battery row shows «нет батареи» (no battery). The robot does not react to a low charge in this state and does not go to deep sleep because of it.

## 5. Radar and amplifier

Both modules are powered from the 5 V rail.

| Module | Log line | How to check |
|---|---|---|
| LD2410C radar | `radar: frames arriving` | Sit in front of the robot. On the Sensors tab the «Радар» (radar) row shows a distance in centimetres and the word «сидит» (sitting) or «движется» (moving). |
| Amplifier and speaker | `speaker: I2S 16000 Hz` | On the Filming tab, in the sounds block («Звуки»), click «Крик» (scream). |

If the radar row says «нет ответа» (no answer), check the 5 V supply and whether TX and RX are swapped.

The sounds for the speaker are uploaded to the robot in steps 5 and 8 of [flashing.md](flashing.md). The speaker volume is set with the slider on the Settings tab. The slider does not affect the buzzer volume.

## 6. Servos

1. Connect only the logic to the PCA9685: VCC, GND, SDA, SCL. The line `servos: PCA9685 ready` appears in the log.
2. Turn the power off. Connect V+ and GND of the PCA9685 to the 5 V rail. The 470-1000 uF capacitor sits right at the terminals.
3. Connect the servos to channels 0-5 without horns and without enclosure parts.
4. Switch the robot on. On the Filming tab, in the gestures block («Жесты»), click «Расслабиться» (relax). The servos go to the neutral position, and half a second later the firmware removes the signal from them.
5. Fit the horns and parts the way they must sit in the neutral position.

| Channel | Part | Neutral position | Servo angle |
|---|---|---|---|
| 0 | Head | Looks straight ahead. | 90 |
| 1 | Paw | Retracted. | 20 |
| 2 | Jaw | Closed. | 80 |
| 3 and 4 | Ears | Slightly raised. | 103 |
| 5 | Tail | Centred. | 90 |

6. Check the gestures one by one: «Мотать головой» (head shake), «Уши вверх» (ears up), «Уши назад» (ears back), «Вилять хвостом» (tail wag), «Укусить» (bite).
7. Check the paw: «Замах лапой» (paw windup), «Удар лапой» (paw swipe), «Убрать лапу» (paw retract). In both end positions the paw must not touch the rangefinder or the enclosure. A paw that runs into an obstacle strips the gear teeth.

If a part hits the enclosure or a servo buzzes in an end position, change the limits in `src/config.h`, build the firmware and upload it again.

| Constant | Value | What it sets |
|---|---|---|
| `SRV_HEAD_CENTER` | 90 | The angle at which the head looks straight ahead. |
| `SRV_HEAD_RANGE` | 70 | How many degrees the head turns to each side. |
| `SRV_PAW_RETRACTED` | 20 | Paw retracted. |
| `SRV_PAW_EXTENDED` | 150 | Paw fully extended. |
| `SRV_JAW_CLOSED` | 80 | Jaw closed. |
| `SRV_JAW_OPEN` | 130 | Jaw open. |
| `SRV_EAR_DOWN` | 40 | Ears down. |
| `SRV_EAR_UP` | 130 | Ears up. |
| `SRV_TAIL_CENTER` | 90 | Tail centred. |
| `SRV_TAIL_RANGE` | 50 | How many degrees the tail swings to each side. |
| `SERVO_MIN_US` and `SERVO_MAX_US` | 500 and 2500 | Pulse length for angles 0 and 180. |

### Checking the head direction

1. Put the robot facing you and click «Хозяин прямо передо мной» (the owner is right in front of me) on the Sensors tab.
2. Turn the body of the robot by hand to the left by about 45 degrees.
3. On the Filming tab click the gesture «Смотреть на хозяина» (look at the owner).

The head must turn to the right, towards you. If it turns to the left, the head servo is mounted mirrored. Flip it so that the shaft points the other way.

## 7. Motors

Do the first motor run on a stand, with the wheels in the air.

### On a stand

1. Put the robot on a box or a stack of books so that the wheels hang in the air and the three cliff sensors look at the surface of the stand from a height of 3-8 mm.
2. Turn the power off and connect the VM pin of the DRV8833 to the 5 V rail.
3. Switch the robot on. On the Sensors tab click «Откалибровать край» (calibrate edge).
4. On the Settings tab tick the wheels checkbox («Колёса») and click Save («Сохранить»).
5. On the Filming tab, in the wheels block («Колёса»), move the speed slider («Скорость») all the way to the left and choose the duration («Длительность») 200.
6. Click the up arrow. Both wheels turn forward for 0.2 seconds.
7. Click the left arrow. The left wheel turns backward, the right wheel forward.

If the cliff sensors see a void under them, the firmware decides that the robot was lifted. In this state it has an angry face, the wheels twitch for 0.4 seconds, and the drive buttons do not work. When the robot stands still like this for 5 seconds, the firmware stops treating it as lifted, but the wheels stay blocked and the row «Порог края сейчас» shows a warning. Put a surface under the sensors and repeat the calibration.

| What you see | What to do |
|---|---|
| The left wheel turns backward on the up arrow. | Set `MOTOR_LEFT_INVERT 1` in `src/config.h` or swap the wires of the left motor. |
| The right wheel turns backward on the up arrow. | Set `MOTOR_RIGHT_INVERT 1` or swap the wires of the right motor. |
| On the left arrow the left wheel turns forward and the right wheel backward. | The motors are swapped. Swap their connection to the AOUT and BOUT outputs. |
| At low speed the motors hum and do not turn. | Raise `MOTOR_MIN_DUTY`. It is 70 now. |

### On the desk

1. Put a pillow on the floor by the desk and keep your hand next to the robot.
2. Put the robot on the desk and click «Откалибровать край».
3. Approach the desk edge in short steps: low speed, duration 300, up arrow.
4. At the edge the robot must stop by itself and stop driving forward. It still drives backward and turns on the spot.
5. Move the robot away from the edge and click «К краю» (to the edge) in the maneuvers block («Манёвры»). The robot drives to the edge and backs off by 2 cm.

The fall protection works in the firmware on every motor control step, including manual driving from the panel. If the robot did not stop in step 4, do not continue: go back to the "Cliff sensor calibration" section.

### Distance calibration

The robot does not measure the distance travelled. It drives for a set time and computes the distance from the constant `MOTION_CM_PER_S`, which is 12 cm/s now.

1. Mark the position of the robot on the desk.
2. In the maneuvers block enter the parameter 10 and click «Вперёд, см» (forward, cm).
3. Measure with a ruler how many centimetres the robot travelled.
4. Write into `MOTION_CM_PER_S` the number 12 multiplied by the measured distance and divided by 10.

Turns use the gyroscope. You do not need to calibrate them.

## The first 15 minutes

After every power-on the robot behaves well for 15 minutes. There are no pranks during this time.

| Time | What the robot does |
|---|---|
| First seconds | Waits up to 6 seconds to be put on the desk. Then calibrates the gyroscope and the touch pads. If the cliff thresholds are 0, it picks them from the desk under it. |
| Boot | Closed eyes on the screen. A rising chirp sounds at the end. |
| Up to 15 minutes | Blinks, shifts its gaze, moves its ears and tail, sometimes sighs. It reacts to touches, shaking and lifting from the first second. |
| After 15 minutes | Schedules the first prank. At toxicity level 2 the mean wait is 10 minutes. |

During this time the State tab («Состояние») shows «Добрый период: да» (honeymoon: yes), and the row «Следующая проказа» (next prank) shows how much time is left until the honeymoon ends. The duration is set in the settings, field «Добрый после включения, мин» (nice after power-on, min).

If the owner is away for 20 minutes, the robot falls asleep: the screen goes dark, the servos are relaxed. A touch, a clap, shouting, shaking and a person appearing in front of the radar wake it. After 180 minutes without the owner the robot goes to deep sleep. A touch on the head wakes it from deep sleep, the robot then boots as at power-on, and the honeymoon starts again.

Every 10 minutes the robot wakes by itself for a few seconds. It stays silent, does not move and does not start Wi-Fi: it checks the battery and listens to the radar for 3 seconds. If nobody is in front of the radar, it goes back to sleep. If a person is there, the robot boots without the chirp, and the pranks go on without a honeymoon. Without a radar only a touch on the head wakes the robot from deep sleep.

## Cliff sensor calibration

A TCRT5000 sensor shines down with an infrared LED and measures the reflection. The firmware remembers the reading above the desk and treats everything above the threshold as an edge.

| Parameter | Value | Where |
|---|---|---|
| Margin above the desk reading | 35 % | `CLIFF_MARGIN_PCT` |
| Smallest margin | 300 ADC counts | `CLIFF_MIN_DELTA` |
| Reading range | 0-4095 | |

The threshold equals the reading above the desk plus the margin. The larger of the two margins is used.

### When to calibrate

1. The robot stands on the working desk, all three sensors above the desktop.
2. On the Sensors tab click «Откалибровать край» (calibrate edge) and do not touch the robot for a second.
3. The new thresholds are written to memory and appear on the Settings tab in the block «Пороги датчиков» (sensor thresholds).

Repeat the calibration after you move to another desk and after you change the height of the sensors.

While the thresholds are zero, the firmware picks them by itself at every power-on, once the robot stands on the desk. Save («Сохранить») leaves the zeros alone. Only «Откалибровать край» or a value entered by hand writes numbers to memory. To bring auto-calibration back, enter 0 in the three edge fields and click Save. The thresholds in use right now are on the Sensors tab in the row «Порог края сейчас».

Thresholds that you enter in the fields by hand take effect at once.

A calibration is accepted only when the reading above the desk is 3000 or lower. Otherwise the sensor reports an edge and the robot does not drive in that direction until a calibration succeeds on a surface the sensor can see. A calibration does not start while the wheels are turning.

### Black or glossy desk

A black matte surface absorbs infrared light, glass lets it through. Above such desks the sensor reading is close to the reading above a void. If the difference between the desk and the void is less than 300 counts, the sensor cannot tell the edge. When the reading above the desk is higher than 3000, the firmware rejects the calibration: the log shows the line `calibration rejected`, and the robot does not drive on such a desk.

| What to try | How |
|---|---|
| Look at the difference | On the Sensors tab write down the reading above the desk and above a void for each sensor. |
| Lower the sensors | Put them closer to the desk, down to 3 mm. The reflection grows. |
| Set the thresholds by hand | In the block «Пороги датчиков» enter a number halfway between the desk reading and the void reading. |
| Change the surface | Put a light matte mat on the desk, the size of the area where the robot drives. |
| Give up driving | Clear the wheels checkbox («Колёса»). The other pranks work. |

On a glossy surface the reading depends on the angle. Check it in several places on the desk before you enable the wheels.

## Touch calibration

The firmware remembers the resting reading of each pad. A reading above 130 % of the resting value counts as a touch. The resting value slowly adjusts by itself while the pad is not touched.

1. Take your hands off the robot.
2. On the Sensors tab click «Откалибровать касание» (calibrate touch).
3. Touch each pad and check the exclamation mark in the touch row («Касание»).

| What you see | What to do |
|---|---|
| A pad triggers by itself. | Raise the field «Касание, % от покоя» (touch, % of rest) on the Settings tab, for example to 150. Shorten the pad wire and move it away from the motors. |
| A pad does not feel a finger through the enclosure. | Lower the field to 115-120. Check the plastic thickness: a pad works through a layer of up to 2 mm. |
| The pad reading is 0. | The wire is not connected. The log has the line `reads 0`. |

A new value of the field takes effect at once. The same threshold is used for the wake from deep sleep. Allowed range: 101-300.

A long touch on the head counts from three seconds. The value is `TOUCH_LONG_MS`.

## Display tuning

A correct picture: black background, bluish-white eyes, and red-orange eyes on the angry face. You switch the angry face on with the button «Злой» (angry) on the Filming tab.

ST7735S modules from different batches differ in picture offset and colour order. The settings are in two files. After an edit, build and upload the firmware again.

| What you see | What to change | File |
|---|---|---|
| A strip of garbage 2-3 pixels wide along one edge. | `cfg.offset_x` and `cfg.offset_y`. They are 2 and 1 now. Try 0 and 0, then 2 and 3. | `src/hal/display_config.h` |
| The colours look like a negative. | `cfg.invert = true` | `src/hal/display_config.h` |
| The angry face is blue. | `cfg.rgb_order = true` | `src/hal/display_config.h` |
| The picture is rotated. | `TFT_ROTATION`. The values 0, 1, 2, 3 rotate the picture in steps of 90 degrees. | `src/config.h` |
| The picture tears or shows garbage. | `TFT_SPI_HZ 27000000`. Shorten the display wires. | `src/config.h` |
| The screen is dark. | Check the BL pin: it connects to 3V3. | |

## Heading reset

The firmware computes the heading of the robot from the gyroscope. Zero is the position at power-on. The head and the wheels turn "to the owner" towards this zero.

1. Sit in your usual place.
2. Put the robot facing you.
3. On the Sensors tab click «Хозяин прямо передо мной» (the owner is right in front of me).

The radar reports only the distance, without the angle. If you move to another seat, repeat the reset. Repeat it also when the head of the robot starts to look past you: the gyroscope heading drifts over time.

## Toxicity and quiet hours

You choose the toxicity level on the Settings tab.

| Level | Mean interval between pranks | Which pranks are available |
|---|---|---|
| 0 | No pranks. | Reflexes, the face and the fake button work. |
| 1 | 30 minutes | Ten pranks of level one. The list is in [pranks.md](pranks.md). |
| 2, the default | 10 minutes | Adds `cat_mug`, `play_dead`, `sneak`, `capslock`. |
| 3 | 4 minutes | Same as level 2. |

By default quiet hours run from 23 to 8. Noisy pranks do not start during this time, the robot does not giggle before a prank, does not sigh and does not beep while it is held. Silent pranks remain: `edge_peek`, `stare`, `sneak`, `capslock`, `telegram`.

1. Tick the quiet hours checkbox («Тихие часы»).
2. Enter the start and end hours in the fields «С часа» (from hour) and «До часа» (to hour).
3. Enter your time zone in the field «Часовой пояс, часов от UTC» (time zone, hours from UTC). For Moscow it is 3.
4. Click Save («Сохранить»).

The robot takes the time from the internet over Wi-Fi. Until the time is received, quiet hours do not apply. In this case the panel header says «Время неизвестно» (time unknown).

## Pairing the keyboard

The robot can pretend to be a Bluetooth keyboard. In the device list of the computer it is called `Wireless Keyboard`. By default the keyboard is off. Only the owner can connect it, from the web panel.

1. On the Settings tab, in the block «Клавиатура по Bluetooth» (Bluetooth keyboard), click «Разрешить сопряжение 2 мин» (allow pairing for 2 min).
2. Within two minutes open the Bluetooth settings on the computer and add the device `Wireless Keyboard`. You do not need to enter a code.
3. The panel header shows «Клавиатура подключена» (keyboard connected).

The pairing button ticks the checkbox «Разрешить проказы с клавиатурой» (allow keyboard pranks) by itself. After pairing, the robot connects to this computer without the pairing window. The robot disconnects a device that tries to connect outside the window and without an earlier pairing.

The firmware can press only six actions from a list. There are no other keys in the code. The robot cannot type text.

| Action | Used by the `capslock` prank |
|---|---|
| Caps Lock | Yes |
| Scroll Lock | Yes |
| Volume down | Yes |
| Mouse shift by 2 pixels and back | Yes |
| Volume up | No |
| Mute | No |

To unpair the keyboard, click «Забыть сопряжения» (forget pairings), clear the checkbox and remove `Wireless Keyboard` from the Bluetooth list on the computer.

Do not connect the keyboard to a work computer that holds data of other people.

## Telegram setup

The robot writes to the owner through a Telegram bot.

1. In Telegram open a chat with `@BotFather` and send the command `/newbot`.
2. Answer two questions: the name of the bot and its username. The username must end with `bot`.
3. BotFather sends a token like `123456789:AAH...`. Copy it.
4. Open a chat with your new bot and send it any message. A bot cannot write first.
5. Open the address from the example in the browser and put your token in place of `TOKEN`.

```
https://api.telegram.org/botTOKEN/getUpdates
```

6. In the answer find the fragment `"chat":{"id":` and the number after it. This is the Chat ID.
7. On the Settings tab, in the «Telegram» block, tick «Писать в Telegram» (write to Telegram), paste the token and the Chat ID, click Save.
8. Click «Отправить тест» (send test). The bot sends the message «Проверка связи. Это твой робот. Да, тот самый.»

### Telegram limits

1. The token is stored in the memory of the robot in plain text. Create a separate bot for the robot.
2. The connection to the server is encrypted, but the firmware does not verify the server certificate.
3. At least 20 seconds pass between two messages. The `telegram` prank runs at most once in 3 hours.
4. You need Wi-Fi with internet access. Without a network the messages wait in a queue with four places.

The messages of the robot are in Russian. At critical charge the robot sends the message «Я умираю. Батарея села. Заряди меня, живодёр.», yawns and goes to deep sleep 10 seconds later. The message is sent once per discharge. If you connect the charger within these 10 seconds, the robot does not fall asleep.

## What next

| File | What is in it |
|---|---|
| [pranks.md](pranks.md) | The character of the robot and every prank step by step. |
| [web-panel.md](web-panel.md) | Panel tabs, film mode, API routes. |
| [troubleshooting.md](troubleshooting.md) | Problems by module. |
