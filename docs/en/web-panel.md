# Web panel

[Русская версия](../web-panel.md)

The panel opens in the browser of a phone or computer. It is a single page served by the robot. It refreshes the data once a second. You use the panel to configure the robot, to start pranks for filming and to check the sensors.

The panel asks for a login and a password. The login is `troll`. Every robot has its own password of 10 characters: the robot shows it on the screen when it starts the access point and prints it in the log at every boot in the line `settings: device password`. The same password protects the access point and the update over Wi-Fi. The panel works over plain HTTP, the robot is made for a home network.

The panel is in Russian. This file gives the meaning of each label in English and the label on the screen in «quotes».

## How to open it

| Network the phone or computer is on | Panel address |
|---|---|
| Access point of the robot `TROLL-xxxx`, the device password | `http://192.168.4.1` |
| Home network that the robot is connected to | `http://troll.local` or the address of the robot on the network |

The first connection is described step by step in [first-boot.md](first-boot.md).

## Header

Next to the name there is a badge with the firmware version: Lite or Full. In Lite the panel hides everything about the wheels: the wheels checkbox, the maneuvers, the drive pad, the cliff thresholds and calibration, the motor test, the cliff sensor rows.

The header holds status badges. They are visible on every tab.

| Badge | What it shows |
|---|---|
| Wi-Fi | The address of the robot on the home network or the name of its access point. |
| Time | The current hour or «Время неизвестно» (time unknown). Quiet hours depend on the time. |
| Battery | The charge percentage and the word «зарядка» (charging). Without a battery it says «Батареи нет» (no battery). |
| Filming | Appears when film mode is on. |

## State tab («Состояние»)

| Row | Meaning | What it shows |
|---|---|---|
| «Состояние» | State | What the robot is doing. The list of states is in [pranks.md](pranks.md). |
| «Сейчас» | Now | The title of the prank that is running or being prepared. |
| «Следующая проказа» | Next prank | Time to the next prank. During the honeymoon it shows the time to its end. |
| «Хозяин рядом» | Owner present | Whether the robot sees the owner. |
| «Тихие часы» | Quiet hours | Whether quiet hours are on now. |
| «Добрый период» | Honeymoon | Whether the first 15 minutes after power-on are running. |
| «Работает» | Uptime | Time since power-on. |
| «Память свободна» | Free memory | Free RAM of the controller. |

Below the table there are four mood scales: boredom, grudge, boldness, fatigue.

| Button | Meaning | What it does |
|---|---|---|
| «Уложить спать» | Put to sleep | Puts the robot to sleep. An owner who sits in front of the radar does not interrupt this sleep. A touch, a clap and a shout do. |
| «Разбудить» | Wake | Brings the robot out of sleep. |
| «Сбросить настроение» | Reset mood | Returns the scales to the start values. |

## Pranks tab («Проказы»)

Each prank has a title, a name in the code, a run count, a reaction count and the time of the last run. The bar shows the weight `learned`: how often the owner reacted to this prank. Pranks that are not available now are shown pale.

| Button | Meaning | What it does |
|---|---|---|
| «Запустить» | Run | Starts the prank at once, bypassing the schedule. |
| «Остановить текущую» | Stop the current one | Interrupts the prank and returns the body to the starting position. |

The Run button does not check the toxicity level, the quiet hours and the cooldown. With the wheels checkbox («Колёса») cleared the driving pranks `cat_mug`, `edge_peek` and `sneak` do not start, the panel answers «Колёса выключены в настройках» (wheels are off in the settings). Before you run them, make sure the cliff sensors are calibrated. In Lite these three pranks are not in the list, and `dodge` and `phone_vib` work with the head and the ears. The `gift` prank starts from the button even without the New Year pack checkbox; on schedule only with it.

During a firmware update the panel answers «Идёт обновление, робот стоит на месте» (update in progress, the robot stands still).

While the robot is falling or held, the run does not work.

## Filming tab («Съёмка»)

The tab serves two jobs: filming videos and checking the hardware. Each face, gesture, sound and maneuver is started with its own button.

| Block | Meaning | What is in it |
|---|---|---|
| «Режим съёмки» | Film mode | The checkbox that turns the mode on. |
| «Выражения» | Expressions | 18 faces. |
| «Жесты» | Gestures | 23 servo gestures. |
| «Звуки» | Sounds | 21 sounds. If a button has the hint «нет wav, будет пищалка» (no wav, the buzzer will play), there is no sound file in memory. |
| «Манёвры» | Maneuvers | 12 maneuvers. For the maneuvers «Вперёд», «Назад», «Поворот», «К направлению» and «Бродить» (forward, backward, turn, to heading, wander) the number comes from the field «Параметр» (parameter). |
| «Колёса» | Wheels | A speed slider from 30 to 100 %, a step duration from 200 to 1000 ms and nine direction buttons. The button in the centre stops the motors. |
| «Подбросить событие» | Provoke an event | A list of sensor events. The robot reacts to the chosen event the same way as to an event from a sensor. |

With the wheels checkbox cleared, the maneuvers and drive buttons answer with the error «Колёса выключены в настройках» (wheels are off in the settings).

The wheels setting also works inside the firmware: with the checkbox cleared the motors get no signal, whichever part of the code asks for it.

Maneuver parameters are limited: forward and backward up to 100 cm, turn up to 720 degrees each way, wander up to 120 seconds, wiggle up to 5000 ms.

After the event «Батарея критическая» (battery critical) the robot says goodbye and goes to deep sleep 10 seconds later. You can wake it with a touch on the head or with the `RESET` button. Without a battery this event has no effect. The event «Свободное падение» (free fall) triggers the scream and the state «Лежит без чувств».

### Film mode

In normal life the robot waits for minutes and hours. In film mode the waits are removed.

| What changes | Normal mode | Film mode |
|---|---|---|
| Honeymoon after power-on | 15 minutes | Does not apply. |
| Quiet hours | Apply. | Do not apply. |
| Cooldown between runs of one prank | From 20 minutes to 3 hours | Does not apply. |
| Smallest pause between pranks | 15 seconds | 5 seconds |
| Pause before a prank | 1-3 seconds | 0.5 seconds |
| Pauses inside a prank | As in the prank description | Not longer than 0.5 seconds |
| Long waits inside a prank | Minutes | Seconds. The values are in [pranks.md](pranks.md). |

### Filming procedure

1. Set up the camera and the robot.
2. On the Sensors tab click «Хозяин прямо передо мной» (the owner is right in front of me). The robot must face the place where the owner sits in the shot.
3. On the Filming tab tick «Режим съёмки» (film mode).
4. On the Pranks tab click «Запустить» (run) next to the prank you need.
5. After filming, clear the film mode checkbox.

If you leave the checkbox ticked, the robot pranks without cooldowns and without quiet hours. Film mode is not written to memory: it is off after a restart and after deep sleep.

## Sensors tab («Датчики»)

The tab shows the sensor readings and refreshes twice a second. An exclamation mark after a number means that the sensor has triggered.

| Row | Meaning | What it shows |
|---|---|---|
| «Ускорение x / y / z, g» | Acceleration | Accelerometer. On the desk z is about 1. |
| «Гироскоп x / y / z, °/с» | Gyroscope | Rotation rate. |
| «Направление, °» | Heading | Rotation angle of the body. 0 is the direction to the owner. |
| «Наклон / крен, °» | Pitch / roll | Tilt forward and sideways. |
| «Неподвижен» | Still | The robot stands and nobody touches it. |
| «Падает / перевёрнут» | Falling / flipped | Fall and flip flags. |
| «Поднят / трясут» | Lifted / shaken | Lift and shake flags. |
| «Дальномер, мм» | Rangefinder | Distance to the object in front, or «пусто» (empty). |
| «Край слева / справа / сзади» | Edge left / right / rear | Readings of the three cliff sensors, from 0 to 4095. |
| «Порог края сейчас» | Edge threshold now | The thresholds the sensors work with right now. The word «нет» (none) means that the calibration of this sensor was rejected and it reports an edge. A warning appears here when the cliff sensors cannot be trusted and the wheels are blocked. |
| «Последняя калибровка» | Last calibration | The result of the last calibration started from the panel. |
| «Касание голова / спина / нос» | Touch head / back / nose | Readings of the three pads. |
| «Микрофон, огибающая / пик» | Microphone, envelope / peak | Sound level. While the robot itself plays a sound, drives or moves its servos, and 0.4 seconds after, the values are zero: the robot does not listen to itself. |
| «Радар» | Radar | Distance to the person, and whether they move or sit. While the robot drives and one and a half seconds after, the reading is frozen. |
| «Батарея» | Battery | Voltage, percentage, charging. Without a battery it says «нет батареи» (no battery). |
| «Кнопка выключения» | Power button | Whether the fake button is pressed. |
| «Моторы работают» | Motors running | Whether the wheels are turning. |

| Button | Meaning | What it does |
|---|---|---|
| «Откалибровать край» | Calibrate edge | Remembers the desk readings under the three sensors and writes the thresholds to memory. A reading above 3000 is rejected. The calibration does not start while the robot drives. |
| «Откалибровать касание» | Calibrate touch | Remembers the resting readings of the pads. |
| «Хозяин прямо передо мной» | The owner is right in front of me | Resets the heading to zero. |

The calibrations are described in [first-boot.md](first-boot.md).

### Self-test

The «Самопроверка» (self-test) block is on the Sensors tab under the calibration buttons. The robot tests its modules one by one and shows one row per module. Pranks and reflexes are off for the time of the test and come back by themselves afterwards.

| Button | What it does |
|---|---|
| «Проверить всё» (test everything) | Tests every module except the motors. Takes up to 40 seconds. |
| «Проверить моторы» (test the motors) | Turns every wheel for 0.3 seconds forward and back. Hold the robot in your hands so that the three cliff sensors see nothing. The test does not start on the desk. |
| «Проверить модуль» (test a module) | Tests the module chosen in the list. |

| Verdict | Meaning |
|---|---|
| «исправно» | The firmware tested the module by itself. |
| «неисправно» | The firmware found a fault. The text under the data says what to check. |
| «оцени сам» | A person is needed: look at the screen, listen to the sound, touch a pad, clap. |
| «пропущено» | The module was not found or the test does not apply to it. |

During the touch and the microphone test a request appears above the table: which pad to touch and when to clap. Every action gets 5 seconds. The modules and the data fields are described in [testing.md](testing.md).

## Settings tab («Настройки»)

The settings are written to the memory of the robot with the Save button («Сохранить»). The Cancel button («Отменить») puts the saved values back into the fields. Until the settings have loaded from the robot, the Save button is disabled.

| Field | Meaning | Default | Range | When it takes effect |
|---|---|---|---|---|
| «Уровень вредности» | Toxicity level | 2 | 0-3 | At once. |
| «Тихие часы» | Quiet hours | On | | At once. |
| «С часа», «До часа» | From hour, to hour | 23 and 8 | 0-23 | At once. |
| «Часовой пояс, часов от UTC» | Time zone, hours from UTC | 3 | from -12 to 14 | At once. |
| «Звук» | Sound | On | | At once. Turns off both the speaker and the buzzer. |
| «Громкость динамика» | Speaker volume | 60 % | 0-100 % | At once. Does not affect the buzzer. |
| «Колёса» | Wheels | On | | At once. Lite has no checkbox, the wheels are always off. |
| «Новогодний набор» | New Year pack | Off | | At once. Turns on the hat above the eyes, the `jingle` sound and the `gift` prank in the schedule. |
| «Добрый после включения, мин» | Nice after power-on, min | 15 | 0-600 | At once. |
| «Спать без хозяина через, мин» | Sleep without the owner after, min | 20 | 1-1440 | At once. |
| «Глубокий сон без хозяина через, мин» | Deep sleep without the owner after, min | 180 | 0-10080, 0 turns deep sleep off | At once. |
| «Сеть», «Пароль» | Wi-Fi network and password | Empty | | At once: the robot reconnects. |
| «Имя в сети» | Host name | `troll` | Up to 31 characters | After a restart. |
| «Край слева», «Край справа», «Край сзади» | Edge left, right, rear | 0 | 0-4095, 0 turns on auto-calibration | At once. With auto-calibration the fields keep the zeros, the thresholds in effect are on the Sensors tab. |
| «Касание, % от покоя» | Touch, % of rest | 130 | 101-300 | At once. |

The panel shows the saved Wi-Fi password as asterisks. An empty network or password field erases nothing on save. The button «Забыть сеть» erases the network.

| Button | Meaning | What it does |
|---|---|---|
| «Забыть сеть» | Forget network | Erases the Wi-Fi name and password. The robot stays with its own access point. |
| «Сбросить обучение» | Reset learning | Erases the prank weights and run counters. |
| «Перезагрузить» | Restart | Restarts the firmware. |

## Update tab («Обновление»)

| Block | Meaning | Which file to upload |
|---|---|---|
| «Прошивка» | Firmware | `firmware.bin` from the folder `.pio\build\esp32s3_full` or `.pio\build\esp32s3_lite`, by the version of the robot. |
| «Файловая система» | File system | `littlefs.bin` from the same folder. It holds the sounds. |

For the time of the update the robot stops, aborts the prank and falls asleep. Driving, maneuvers and prank starts answer with error 409 during this time. A second upload started at the same time is refused. After the upload the robot restarts by itself. The firmware version is shown at the bottom of the tab. How to get both files is described in [flashing.md](flashing.md).

## JSON API

The panel works through an HTTP API on port 80. You can control it from your own scripts. The body of a POST request is JSON and not longer than 2048 bytes.

The answer to a command looks like this. The `msg` text is in Russian.

```
{"ok":true,"msg":"Готово"}
```

On an error the `ok` field is `false` and the response code is 400, 403, 404, 409 or 503.

Every request passes HTTP Digest authentication: login `troll`, the device password. Every request other than GET must carry the header `X-Troll: 1`. Without the header the robot answers with code 403, without the password with code 401.

| Method and route | Request body | What it does |
|---|---|---|
| `GET /` | | The panel page. |
| `GET /api/state` | | State, mood, prank list, Wi-Fi, battery, version. The field `variant` answers `lite` or `full`, the field `packNewYear` shows the pack checkbox. |
| `GET /api/sensors` | | Sensor readings. |
| `GET /api/settings` | | Settings and the field `variant`. The Wi-Fi password is replaced with `***`. In Lite `wheelsEnabled` is always `false` and a posted value is not accepted. |
| `POST /api/settings` | Any settings fields | Changes the given fields and writes the settings to memory. Empty strings in `wifiSsid` and `wifiPass` are skipped. `{"wifiForget":true}` erases the network. |
| `POST /api/prank/run` | `{"name":"stare"}` | Starts a prank. A driving prank with the wheels off gives error 409. |
| `POST /api/prank/stop` | | Stops the prank. |
| `POST /api/cmd` | `{"id":"...","arg":0,"text":""}` | A command to the brain of the robot. The command list is in the next table. |
| `POST /api/drive` | `{"l":0.5,"r":0.5,"ms":300}` | Drives. `l` and `r` from -1 to 1, `ms` from 20 to 3000. Zeros stop the motors. |
| `POST /api/calibrate/cliff` | | Queues a calibration of the cliff sensors. A second later the result is in the `calNote` field of `GET /api/sensors`. |
| `POST /api/calibrate/touch` | | Queues a calibration of the pads. The result is in the same field. |
| `POST /api/heading/reset` | | Resets the heading to zero. |
| `GET /api/sounds` | | The sound list with number, name and a flag that tells whether the wav file exists. |
| `GET /api/selftest?module=all` | | Starts the self-test and answers at once. `module` is `all` or module names separated by commas, for example `touch,mic`. The `motors` module starts only with the header `X-Troll: 1`. The parameter `force=1` allows the motor test on the desk. When a test is already running or an update is in progress, the answer is 409. |
| `GET /api/selftest/result` | | The results of the self-test. Repeat the request while the `running` field is `true`. |
| `POST /api/reboot` | | Restarts the robot. |
| `POST /update` | File in the form field `file` | Uploads the firmware. |
| `POST /updatefs` | File in the form field `file` | Uploads the file system. |

### The /api/selftest/result answer

| Field | What it holds |
|---|---|
| `running` | Whether a test is running. |
| `runId` | The number of the run since power-on. 0 means no test has been started. |
| `current` | The name of the module being tested now. |
| `prompt`, `promptRu` | The request to the person, in English and in Russian. |
| `aborted` | The reason why the test did not take place. |
| `results` | An array. Every module has the fields `module`, `verdict`, `detail`, `hint`, `hintRu`. `verdict` is `PASS`, `FAIL`, `SKIP` or `CHECK`. |
| `summary` | The number of verdicts of each kind: `pass`, `fail`, `skip`, `check`. |

### /api/cmd commands

| `id` | `arg` | `text` | What it does |
|---|---|---|---|
| `express` | Face number or name | | Shows a face. |
| `gesture` | Gesture number | | Performs a gesture. |
| `maneuver` | Maneuver number | The parameter as a number in a string | Performs a maneuver. You can also pass the parameter in the numeric field `param`. |
| `say` | Sound number | Sound name | Plays a sound. One of the two fields is enough. |
| `sleep` | | | Puts the robot to sleep. |
| `wake` | | | Brings the robot out of sleep. |
| `reset_mood` | | | Resets the mood. |
| `reset_learning` | | | Erases the learning. |
| `film` | 0 or 1 | | Turns film mode off or on. |
| `provoke` | Event number | | Provokes a sensor event. |
| `stop` | | | Stops the prank. |

### Face numbers

| No. | Name | No. | Name | No. | Name |
|---|---|---|---|---|---|
| 0 | `neutral` | 6 | `evil` | 12 | `dizzy` |
| 1 | `sleepy` | 7 | `angry` | 13 | `dead` |
| 2 | `asleep` | 8 | `offended` | 14 | `sad` |
| 3 | `bored` | 9 | `innocent` | 15 | `suspicious` |
| 4 | `smug` | 10 | `surprised` | 16 | `mocking` |
| 5 | `scheming` | 11 | `scared` | 17 | `pleased` |

### Gesture numbers

| No. | Gesture | No. | Gesture | No. | Gesture |
|---|---|---|---|---|---|
| 1 | `LookAtOwner` | 9 | `PawRetract` | 17 | `TailFlick` |
| 2 | `LookAway` | 10 | `Bite` | 18 | `Flail` |
| 3 | `HeadShake` | 11 | `Yap` | 19 | `Shiver` |
| 4 | `Nod` | 12 | `EarsBack` | 20 | `Nap` |
| 5 | `Squirm` | 13 | `EarsUp` | 21 | `Wake` |
| 6 | `PawWindup` | 14 | `EarsPerk` | 22 | `Bow` |
| 7 | `PawSwipe` | 15 | `TailWag` | 23 | `Relax` |
| 8 | `PawTap` | 16 | `TailDroop` | | |

### Maneuver numbers

| No. | Maneuver | Parameter |
|---|---|---|
| 1 | `Stop` | |
| 2 | `Forward` | Centimetres. |
| 3 | `Backward` | Centimetres. |
| 4 | `Turn` | Degrees. A positive number turns right. |
| 5 | `TurnToHeading` | Heading in degrees. 0 is the direction to the owner. |
| 6 | `GoToEdge` | |
| 7 | `AlignEdgeRight` | |
| 8 | `FollowEdge` | |
| 9 | `EdgePeek` | |
| 10 | `Dodge` | |
| 11 | `Wiggle` | Milliseconds. 400 without a parameter. |
| 12 | `Wander` | Seconds. 20 without a parameter. |

### Sound numbers and names

| No. | Name | No. | Name | No. | Name |
|---|---|---|---|---|---|
| 1 | `beep` | 8 | `raspberry` | 15 | `growl` |
| 2 | `chirp_up` | 9 | `scream` | 16 | `notification` |
| 3 | `chirp_down` | 10 | `hehe` | 17 | `sad_trombone` |
| 4 | `smoke_detector` | 11 | `evil_laugh` | 18 | `fart` |
| 5 | `alarm` | 12 | `snort` | 19 | `static` |
| 6 | `tick` | 13 | `sigh` | 20 | `bla_bla` |
| 7 | `purr` | 14 | `yawn` | 21 | `meow` |
| | | | | 22 | `jingle` |

Sounds 1 to 8 are played only by the buzzer. For sounds 9 to 22 the firmware looks for the file `/sounds/name.wav`.

### Event numbers

| No. | Event | No. | Event | No. | Event |
|---|---|---|---|---|---|
| 1 | `TouchHead` | 15 | `Bumped` | 29 | `ObjectAhead` |
| 2 | `TouchHeadRelease` | 16 | `CliffFront` | 30 | `ObjectGone` |
| 3 | `TouchBack` | 17 | `CliffRear` | 31 | `FakeButton` |
| 4 | `TouchBackRelease` | 18 | `CliffClear` | 32 | `FakeButtonLong` |
| 5 | `TouchNose` | 19 | `Clap` | 33 | `BatteryLow` |
| 6 | `TouchNoseRelease` | 20 | `Loud` | 34 | `BatteryCritical` |
| 7 | `TouchHeadLong` | 21 | `Talking` | 35 | `ChargerConnected` |
| 8 | `Shake` | 22 | `Silence` | 36 | `ChargerRemoved` |
| 9 | `FreeFall` | 23 | `OwnerArrived` | 37 | `WifiUp` |
| 10 | `Landed` | 24 | `OwnerLeft` | 38 | `WifiDown` |
| 11 | `Flipped` | 25 | `OwnerNear` | 39 | `TimeSynced` |
| 12 | `Upright` | 26 | `OwnerFar` | 40 | `Tick1s` |
| 13 | `Lifted` | 27 | `OwnerLeaningIn` | | |
| 14 | `PutDown` | 28 | `OwnerLeanedBack` | | |

The numbers come from the enumerations in `src/core/types.h`. If an enumeration changes, the numbers shift.

### PowerShell examples

First enter the device password once per session. The command opens a window with the login filled in.

```
$cred = Get-Credential -UserName troll -Message "Device password"
$hdr = @{ "X-Troll" = "1" }
```

The examples are written for Windows PowerShell 5.1. In PowerShell 7 add the switch `-AllowUnencryptedAuthentication` to every command.

Start a prank.

```
Invoke-RestMethod -Credential $cred -Headers $hdr -Method Post -Uri http://troll.local/api/prank/run -ContentType "application/json" -Body '{"name":"stare"}'
```

Evil face.

```
Invoke-RestMethod -Credential $cred -Headers $hdr -Method Post -Uri http://troll.local/api/cmd -ContentType "application/json" -Body '{"id":"express","arg":"evil"}'
```

Turn 90 degrees to the right.

```
Invoke-RestMethod -Credential $cred -Headers $hdr -Method Post -Uri http://troll.local/api/cmd -ContentType "application/json" -Body '{"id":"maneuver","arg":4,"text":"90"}'
```

Toxicity level 3.

```
Invoke-RestMethod -Credential $cred -Headers $hdr -Method Post -Uri http://troll.local/api/settings -ContentType "application/json" -Body '{"toxicity":3}'
```

Robot state.

```
Invoke-RestMethod -Credential $cred -Uri http://troll.local/api/state
```

### curl example

```
curl --digest -u troll:PASSWORD -H "X-Troll: 1" -H "Content-Type: application/json" -d '{"name":"stare"}' http://troll.local/api/prank/run
```
