# Pranks and character

[Русская версия](../pranks.md)

The firmware has 17 pranks in the Full version and 14 in the Lite version. This file describes how the robot picks a prank, what it does in each one and how it reacts to the owner.

The Lite version stays in place: it has no wheels, cliff sensors, paw, jaw or tail. The pranks `cat_mug`, `edge_peek` and `sneak` are not part of the Lite firmware and the panel does not list them. The pranks `dodge` and `phone_vib` are built on the head and the ears in Lite; their steps are described below together with the Full steps. The other pranks are the same in both versions.

The behaviour and the numbers are taken from the code in `src/core/brain.cpp` and `src/pranks/`. The firmware has not run on hardware yet, so the times and thresholds may change after the first trials.

The web panel and the captions on the screen of the robot are in Russian. This file gives their meaning in English and the text on the screen in «quotes».

## Character rules

Every prank is written by these rules.

1. The robot moves slowly and looks at the owner. Before a prank it squints for 1-3 seconds and turns its head to the owner.
2. When the robot is petted, it turns away. When it is ignored, it demands attention.
3. The grudge is stored in memory and survives a restart.
4. The time to the next prank is random, with an exponential distribution. You cannot guess the moment from past intervals.
5. Pranks come in waves. After a driving prank the fatigue grows, and the robot rests.
6. The robot is mean and safe. It breaks nothing and does not touch the data of the owner. It has quiet hours and a toxicity level from 0 to 3.
7. The robot learns. After a prank it watches whether there was a reaction and changes the weight of this prank.

## Behaviour layers

One layer works at any moment. A higher layer interrupts the lower ones.

| Priority | Layer | What is in it |
|---|---|---|
| 1 | Safety | Fall, lift, flip, critical charge. |
| 2 | Reflexes | Touches, shaking, shouting, the fake button. |
| 3 | Prank | One prank at a time. |
| 4 | Background | Blinking, glances, sighs, dozing. |

When a reflex or the safety layer interrupts a prank, the prank returns the body to the starting position: motors stopped, paw retracted, screen on, neutral face.

Six pranks run in the background: `smoke_det`, `near_rhythm`, `fake_notif`, `echo`, `mimic`, and `dodge` while it is not driving. Such a prank waits most of the time and does not occupy the body. The robot fidgets and answers touches, a shout, the arrival of the owner and a bump, and the prank goes on. After such a reflex the face returns to neutral. The other pranks occupy the whole body.

## States

The current state is shown on the State tab («Состояние») of the web panel.

| Name in the API | Name in the panel | What happens |
|---|---|---|
| `boot` | «Загружается» | The firmware is starting. |
| `idle` | «Ничего не делает» | Background behaviour. A scheduled prank starts only from this state. |
| `scheming` | «Что-то замышляет» | A pause of 1-3 seconds before a prank. |
| `prank` | «Проказничает» | A prank is running. |
| `reflex` | «Реагирует» | A reflex is running. |
| `held` | «В руках» | The robot was lifted. |
| `falling` | «Падает» | Free fall. |
| `dead` | «Лежит без чувств» | After a fall, until a touch or for 60 seconds. |
| `offended` | «Обиделся» | After a shake or a lift. The robot has turned away and does not answer petting. |
| `low_battery` | «Садится батарея» | Sleepy face, complaints, no pranks. |
| `sleep` | «Спит» | The owner has been away for more than 20 minutes. The screen is off, the servos are relaxed. |

## Mood

The mood consists of four scales from 0 to 100. They are shown on the State tab.

| Scale | Start | What raises it | What lowers it | What it affects |
|---|---|---|---|---|
| Boredom | 20 | 0.15 per second while the owner is present and does not touch the robot. 0.05 per second while the owner is away. | 30 at the start of a prank. 10 on each touch. | Shortens the wait before a prank. Raises the chance of most pranks. Above 85 the face becomes sleepy. |
| Grudge | 0 | 20 for a shake, 15 for a lift, 10 for a bump, 10 for being put down on the desk, 5 for a press of the fake button. | 0.02 per second. 2 for each pat on the head. | Raises the chance of `cat_mug`, `play_dead`, `stare`. Above 50 the robot bites on a long pat. |
| Boldness | 50 | 8 for a prank with a reaction. 2 for a shout of the owner. | 5 for a prank without a reaction. 3 for a shout while the robot is offended. | In version 0.1.0 it is only shown in the panel. It does not affect the choice of pranks. |
| Fatigue | 0 | 25 after a driving prank. 10 after a noisy prank without driving. | 0.1 per second. | Lengthens the wait before a prank. Lowers the chance of driving pranks. |

Boldness returns to 50 by itself at 0.01 per second.

The mood is written to memory every 5 minutes and before deep sleep. The button «Сбросить настроение» (reset mood) on the State tab restores the start values.

## Choosing a prank

### When

The mean wait depends on the toxicity level.

| Toxicity level | Mean wait |
|---|---|
| 0 | No pranks. |
| 1 | 30 minutes |
| 2 | 10 minutes |
| 3 | 4 minutes |

The mean is multiplied by two mood factors.

```
wait = mean * (1.5 - boredom / 100) * (1 + fatigue / 100)
```

The product of the factors is limited to the range from 0.25 to 3. The time to the prank is drawn at random from an exponential distribution with this mean. At least 15 seconds pass between two pranks.

A scheduled prank does not start in these cases.

1. The toxicity level is 0.
2. Less than 15 minutes have passed since power-on. This period is called the honeymoon and is set in the settings.
3. The robot is busy: a reflex is running, it is held, offended, asleep, or its battery is low.

### Which

Pranks that are blocked by something right now are removed from the list.

| Condition | When the prank drops out |
|---|---|
| Level | The toxicity level in the settings is lower than the level of the prank. |
| Wheels | The prank needs wheels, and the wheels checkbox («Колёса») is cleared. Lite has no checkbox, and no prank that needs wheels is in its firmware. |
| Pack | The `gift` prank needs the checkbox «Новогодний набор» (New Year pack). |
| Owner | The prank needs the owner, and the owner is not present. The `sneak` prank needs the opposite. |
| Quiet hours | The prank is noisy, and quiet hours are on now. |
| Cooldown | Less than the cooldown of this prank has passed since its last run. |
| Repeat | This prank was the previous one. The rule is dropped if there are no other candidates. |

The owner counts as present if the radar sees them. Without a radar the owner counts as present for 5 minutes after the last touch or sound.

A weight is computed for each remaining prank.

```
weight = desire * (0.2 + learned)
```

The desire is in the range from 0.5 to 2 and depends on the mood. The number `learned` holds the result of learning. The prank is picked at random, with a chance proportional to the weight. The term 0.2 leaves a chance even to a prank that the owner never reacted to.

Before a prank the robot looks at the owner with a squint for 1-3 seconds. In 40 % of cases it giggles while doing so. It does not giggle in quiet hours.

## Learning

Each prank has a number `learned` from 0 to 1. The start value is 0.5.

1. The prank starts. The robot opens a reaction window. Each prank has its own window length, from 20 seconds to 30 minutes. It is given in the prank list.
2. After the prank ends, the robot watches for at least 10 more seconds.
3. If an event from the reaction list happened during this time, the prank counts as a success.
4. The weight moves 15 % towards the result.

```
learned = learned + 0.15 * (result - learned)
```

The result is 1 if there was a reaction and 0 if there was none.

These events count as a reaction.

| Event | Source |
|---|---|
| Touch on the head, back or nose, including release | Touch pads. |
| Shake, lift, bump | MPU6050 and cliff sensors. In Lite a lift comes from the MPU6050 only. |
| Shout, clap | Microphone. |
| The owner leaned towards the robot | Rangefinder. |
| Press of the fake button | BOOT button. |

A prank stopped with the button in the panel does not take part in learning.

The robot does not take itself for the owner. While it plays a sound or drives, and 0.8 seconds after, claps, shouts and speech do not count. After a servo gesture the pause is 0.3 seconds. If a driving prank has already driven up to an object, the rangefinder sees that object, and the owner leaning in does not count.

The weights and run counters are stored in the memory of the robot and survive a restart. The button «Сбросить обучение» (reset learning) on the Settings tab erases the weights and counters.

## Prank list

| Name | Title in the panel | Version | Level | Needs | Noisy | Cooldown | Reaction window |
|---|---|---|---|---|---|---|---|
| `cat_mug` | «Кот и кружка» (cat and mug) | Full | 2 | Wheels, cliff sensors, rangefinder, paw | Yes | 40 minutes | 30 seconds |
| `smoke_det` | «Датчик дыма» (smoke detector) | Both | 1 | Buzzer | Yes | 1 hour | 26 minutes |
| `near_rhythm` | «Почти ритм» (almost a rhythm) | Both | 1 | Buzzer | Yes | 1 hour | 13 minutes |
| `phone_vib` | «Телефон жужжит» (phone buzzing) | Both | 1 | Full: wheels. Lite: head, ears, buzzer | Yes | 20 minutes | 20 seconds |
| `play_dead` | «Мёртвый» (dead) | Both | 2 | Rangefinder or touch pads | Yes | 1 hour | 9 minutes |
| `edge_peek` | «На краю» (on the edge) | Full | 1 | Wheels, cliff sensors | No | 30 minutes | 40 seconds |
| `stare` | «Пялится» (staring) | Both | 1 | Head servo | No | 20 minutes | 2 minutes |
| `dodge` | «Уворачивается» (dodging) | Both | 1 | Rangefinder. Full: wheels. Lite: head, ears | Yes | 30 minutes | 5.5 minutes |
| `echo` | «Эхо» (echo) | Both | 1 | Microphone | Yes | 30 minutes | 5.5 minutes |
| `mimic` | «Передразнивает» (mimicking) | Both | 1 | Microphone, jaw | Yes | 30 minutes | 5.5 minutes |
| `fake_notif` | «Уведомление» (notification) | Both | 1 | Speaker or buzzer | Yes | 45 minutes | 10.5 minutes |
| `sneak` | «Переехал» (moved) | Full | 2 | Wheels, cliff sensors | No | 2 hours | 30 minutes |
| `no_off` | «Не выключается» (does not switch off) | Both | Any | BOOT button | Yes | None | 1 minute |
| `clock` | «Ложная тревога» (false alarm) | Both | 1 | Screen, buzzer | Yes | 30 minutes | 1.5 minutes |
| `whisper` | «Шепчет» (whispering) | Both | 1 | Speaker, rangefinder or touch pads | Yes | 40 minutes | 6 minutes |
| `judge` | «Осуждает» (judging) | Both | 1 | Microphone, head servo | Yes | 30 minutes | 6 minutes |
| `gift` | «Без подарков» (no presents) | Both | 1 | The New Year pack checkbox, clock over Wi-Fi, speaker | Yes | 30 minutes | 3 minutes |

In Lite `mimic` flaps a jaw that is not there: the firmware writes nothing to the empty channel, the sound and the face remain.

The firmware itself checks only the wheels and the presence of the owner. It does not check for the rangefinder, the microphone or the servos before a prank. Without the needed sensor the prank starts and ends with nothing.

In film mode the pauses inside pranks are cut to 0.5 seconds, and long waits are replaced with short ones. The short values are given in the prank descriptions.

## Pranks step by step

### cat_mug

The robot drives to the desk edge, finds an object, looks at the owner and pushes the object off with its paw. Grudge raises the chance of this prank, fatigue lowers it.

1. Scheming face, paw retracted. The robot drives forward until a front cliff sensor sees a void, then backs off by 2 cm.
2. The robot turns left by about 90 degrees. The desk edge is now on the right, on the paw side.
3. The robot drives along the edge until the rangefinder sees an object closer than 110 mm. The search has 25 seconds.
4. The robot stops, turns its head to the owner and waits 1-2 seconds.
5. The paw slowly pulls back for the swing, the eyes look at the paw. The robot looks at the owner once more, for 0.7 seconds.
6. Paw swipe. After 0.6 seconds the robot checks the rangefinder.
7. If the object is gone: evil face, evil laugh, tail wag, the caption «упс» (oops). The paw retracts.

Any of these cases is a failure: the edge was not found, the object was not found in 25 seconds, the object stayed in place after the swipe. The robot snorts, makes an offended face, turns away and backs off by 5 cm.

### smoke_det

The prank imitates a smoke detector with a dying battery. The face is neutral all the time.

1. One short chirp every 60-180 seconds. Frequency 3.2 kHz, length 50 ms.
2. The prank lasts 10-25 minutes.
3. At the start of the prank the robot remembers how far away the owner sits. While the owner leans towards the robot by 30 cm or more from that distance, there are no chirps. There are none either while a hand is closer than 200 mm in front of the rangefinder.
4. If the owner was absent at the start of the prank or sat farther than 150 cm, there are no chirps while the owner is closer than 120 cm.
5. The chirps resume 90 seconds after the owner moves back.
6. An owner who stays close for 2 minutes is treated as sitting in a new place. The robot remembers the new distance and goes on chirping.

The rangefinder takes part in the pause only if it saw nothing in front at the start of the prank. In film mode the chirp sounds every 3 seconds and the prank lasts 20 seconds.

### near_rhythm

1. A beep every 60 seconds, ten times in a row.
2. There is no eleventh beep.
3. One more beep sounds 20-40 seconds after the skipped one.

In film mode the period is 1.5 seconds.

### phone_vib

The prank imitates a phone on vibrate. In Full the wheels jerk forward and backward, the direction changes every 30 ms. In Lite the head and the ears shiver in 40 ms steps while the buzzer hums at 140 Hz for the length of the burst.

1. Innocent face, gaze away from the owner.
2. Two or three bursts of 0.3-0.6 seconds with pauses of 0.4-0.9 seconds.
3. After 1.2 seconds the face becomes neutral.

### play_dead

The prank starts when the owner is not farther than 250 cm by the radar. Without a radar it is enough that the owner counts as present. Grudge raises the chance.

1. The screen goes dark, the servos relax, the sound stops.
2. For the first 2 seconds the robot reacts to nothing.
3. The robot waits up to 8 minutes.
4. The owner leans closer than 150 mm to the rangefinder or touches a pad: the screen flashes white, the evil face appears, a scream sounds, the jaw snaps.
5. After 0.9 seconds the evil laugh sounds and the tail wags.
6. After 2.5 seconds the face becomes neutral.

The rangefinder triggers only if the distance was more than 200 mm before. If nobody came in 8 minutes, the robot turns the screen on and stretches. In film mode the wait is 30 seconds.

### edge_peek

1. The robot drives forward until both front cliff sensors see a void. The nose hangs over the desk edge, the eyes look down.
2. The head turns to the owner, the face is suspicious.
3. The robot looks at the owner for 10-20 seconds.
4. The robot backs off by 4 cm, holds a smug face for 1.8 seconds and returns to neutral.

If the edge is not found in 12 seconds or there is an obstacle closer than 60 mm in front of the nose, the robot backs off without the stare. In film mode the stare lasts 2 seconds.

### stare

1. The head turns to the owner, the face is neutral, the pupils do not move. Blinking and random glances are off.
2. The robot stares for 40-90 seconds. Every 8 seconds it aims the head at the owner again.
3. The robot turns away and sighs. There is no sigh during quiet hours.

In film mode the stare lasts 3 seconds.

### dodge

The prank is armed for 3-5 minutes. The face is neutral.

1. Every 150 ms the robot compares the rangefinder readings.
2. A hand is closer than 200 mm and came closer by more than 15 mm in one step: in Full the robot backs off by 5 cm and turns by 22-38 degrees to a random side. In Lite the head jerks away from the owner's side in 0.12 seconds and the ears flatten; after 1.5 seconds the head and the ears come back in 0.5 seconds.
3. Mocking face, the raspberry sound «пффф», the tail flicks.
4. After 1.5 seconds the face is neutral. For 2.5 more seconds the robot does not react to the hand.
5. The robot dodges the next time after the space in front of the rangefinder is empty beyond 250 mm.

The robot dodges up to 5 times in one prank. In film mode the prank is armed for 60 seconds.

### echo

The prank is armed for 5 minutes.

| What the owner does | What the robot does |
|---|---|
| Claps from one to six times in 1.2 seconds. | After 0.4 seconds it beeps the same number of times with a step of 0.2 seconds. Mocking face. |
| Shouts for longer than 0.25 seconds. | Mumbles "bla-bla" and flaps its jaw. At most once in 3 seconds. |

A clap is a microphone peak above 900 that begins in silence and is over within 0.15 seconds. A shout is an envelope above 600. While the robot counts claps it does not move and makes no sound: its own noise mutes the microphone, and the next clap would be lost. In film mode the prank is armed for 60 seconds.

### mimic

The prank is armed for 5 minutes.

1. The owner speaks: mocking face, the jaw flaps, "bla-bla" sounds. While the owner speaks, this repeats about every 2.5 seconds. While the robot sounds and flaps its jaw, and for 1.2 seconds after, it does not hear the owner: the microphone is muted for that time, and the speech flag needs time to come up again. The mocking face stays on meanwhile.
2. The robot hears again and the owner is silent for 0.8 seconds: the face is neutral.
3. One episode lasts 8 seconds at most.
4. After 1.5 seconds the robot is ready for the next time.

The robot mimics up to 8 times in one prank. The prank never lasts longer than 5 minutes. In film mode the prank is armed for 60 seconds.

### fake_notif

The robot plays a phone notification sound from two to four times in 10 minutes.

1. The first sound plays 5-40 seconds after the start, the next ones with pauses of 90-240 seconds.
2. Before each sound the robot waits for the conditions: the owner is present, the radar sees no movement, the microphone envelope has been below 250 for 3 seconds.
3. The notification sounds. Innocent face, the eyes look up and to the side.
4. After 2.5 seconds the face is neutral.

Without a radar the movement condition is skipped. In film mode the prank lasts 30 seconds, the pauses between sounds are 3 seconds, and 1 second of silence is enough.

### sneak

The prank starts only when the owner is not present.

1. The robot waits 2 more minutes. Bored face. If the owner comes back, the prank ends.
2. Scheming face. The robot drives around the desk in short segments for 15-40 seconds. At an edge and in front of an obstacle it backs off by 3 cm and turns.
3. The robot turns to where the owner sits.
4. The robot freezes: ears up, innocent face.

If the owner comes back during the drive, the robot stops at once with an innocent face. In film mode the robot does not check whether the owner is present: the wait is 3 seconds, the drive is 5 seconds.

### no_off

The prank starts on a press of the fake power button and works at any toxicity level. It does not start on schedule. Each press adds 5 to the grudge.

| Press | What the robot does |
|---|---|
| First | Innocent face, the caption «ты серьёзно?» (are you serious?), the robot shakes its head. |
| Second | The screen goes dark for 2 seconds. Then a smug face, the caption «неа» (nope) and a chuckle. |
| Third | The screen goes dark, the servos relax, the sound stops. After 40 seconds one beep and an evil grin for 1.5 seconds. Then a neutral face. |

The press that starts the prank counts as the first one. The robot skips repeated triggers of the button in the first 0.3 seconds. The robot waits 30 seconds for the next press. If there is none, the prank ends. A press during the two seconds of darkness moves straight to the third stage. A press during the third stage brings the beep closer. In film mode the third stage lasts 3 seconds.

A long press of one and a half seconds starts the access point `TROLL-xxxx` and shows the device password on the screen.

### clock

The false alarm. The prank starts when the owner is within 250 cm by radar.

1. The robot sits with a neutral face for 10-60 seconds.
2. It looks at the owner with the scheming squint for 1.2 seconds.
3. Large digits from 10 to 0 on the screen, one per second, each with a tick of the buzzer.
4. At zero nothing happens for 2.5 seconds.
5. The digits disappear, the face is innocent, the ears go up. After 3 seconds the face is neutral.

In film mode the wait is 1 second and the count starts from 3.

### whisper

The robot mumbles at the edge of hearing and goes silent when the owner comes to make out the words. The prank starts in silence: the microphone hears no speech. It is a background prank.

1. The speaker volume drops to 12 % for the whole prank.
2. After 3-7 seconds the robot plays "bla-bla" with the jaw still. Between repeats 6-15 seconds pass.
3. The owner leans in closer than 150 mm by the rangefinder, touches a pad or comes closer than 60 cm by radar: the sound stops, the face is innocent, the ears go up for 3.5 seconds.
4. After 3-5 mumbles, and no later than 2-5 minutes, the prank ends and the volume returns to the setting.

In film mode the pauses are 1.5 seconds and the prank lasts at most 40 seconds.

### judge

The owner talks for a long time: on the phone, to somebody in the room, to the robot. It is a background prank; it waits for a talker for up to 3-6 minutes.

1. The robot counts speech by the microphone flag. A pause shorter than 2.5 seconds does not break the count, a longer one resets it.
2. The speech reaches 20 seconds: the head turns to the owner in 1.8 seconds, the face is suspicious, the ears go back.
3. The look holds for 4-8 seconds.
4. A long sigh, the robot turns away with a bored face. There is no sigh during quiet hours.
5. After 2.2 seconds the face is neutral.

In film mode 3 seconds of speech are enough and the wait is at most 30 seconds.

### gift

A prank from the New Year pack. Without the checkbox «Новогодний набор» (New Year pack) in the settings it does not start. The robot counts the days to New Year by the clock it gets over Wi-Fi.

1. Pleased face, a look at the owner, the caption «до Нового года N дн.» (N days to New Year) on the screen for 4 seconds. On the last day the caption counts hours, on the day itself it says «сегодня!» (today). Without a clock there is no caption.
2. Neutral face for 20-90 seconds.
3. Sleigh bells, the evil grin, the caption «подарков не будет» (there will be no presents), the tail wags. All together 3.5 seconds.
4. Once or twice per prank. Then a neutral face.

In film mode the wait is 2 seconds.

The other parts of the pack: a red hat with a white trim above the eyes while the checkbox is on, and the sound `jingle` in the sound list on the filming tab.

## Reflexes

A fall, a lift, a flip, a shake, an empty battery and the fake button interrupt a prank. The other reflexes work when the robot is free or a background prank is running. During the other pranks a touch or a shout does not trigger a reflex and counts as a reaction of the owner. While offended, the robot does not answer touches.

| Event | Reaction |
|---|---|
| Short touch on the head | Pleased face for 1 second, the ears twitch. Every third pat in a row gives a suspicious side glance. |
| The head is held for more than 3 seconds | Offended face, the robot turns away and snorts. With grudge above 50 it growls and snaps its jaw. |
| Touch on the back | A shiver, then a tail flick. |
| Touch on the nose | Surprised face, a snort, the robot shakes its head. |
| Shake | The motors stop, 3 seconds of dizziness. Then offended for 30-90 seconds. |
| Free fall | Scream, scared face, white flash of the screen, the motors stop. |
| Landing | A face with crosses for eyes, the servos relaxed. A second later the sad trombone sounds. The robot lies until a touch or for 60 seconds, then recovers for 2 seconds. |
| Lift | Angry face, the wheels twitch for 0.4 seconds, a protest beep every 2 seconds for 30 seconds. With the wheels checkbox cleared the wheels stand still. No beep in quiet hours. |
| Put down on the desk | Offended for 30-60 seconds, the robot has turned away. |
| Flip | Scared face, the servos flail, the alarm sounds. It repeats every 2 seconds until the robot is put upright. |
| Put upright | 2 seconds of dizziness, the robot shakes its head. |
| Bump | Surprised face, a look at the owner. |
| Shout of the owner | Smug face and a chuckle. While offended the robot only lays its ears back. |
| Clap | A look to the side, the ears twitch. |
| The owner arrived | Smug face, the robot turns away for 3 seconds. |
| The owner left | Bored face. The countdown to sleep starts. |
| The owner leaned in | Innocent face for 2.5 seconds. |
| Fake button | Starts `no_off`. |
| Charger connected | Pleased face, purring, tail wag. The goodbye of an empty battery is cancelled. |

## Background behaviour

When the robot is not busy, it does one of these actions every 5-20 seconds.

| Action | Chance |
|---|---|
| Shifts its gaze to a random point | 30 % |
| Squirms: the head, ears and tail move a little | 20 % |
| Twitches its ears | 15 % |
| Wags its tail | 15 % |
| Looks at the owner and turns away after 1.2-2.5 seconds | 15 % |
| Sighs with a bored face. In quiet hours the face is bored and there is no sigh. | 5 % |

With boredom above 85 the face becomes sleepy and the background actions stop.

## Battery and sleep

| Condition | What the robot does |
|---|---|
| Voltage below 3.50 V | Sleepy face, tail down, a yawn, the caption «Батарея садится» (battery is low). No pranks. Every 45-90 seconds the robot yawns and shows «Заряди меня» (charge me). |
| Voltage below 3.35 V | A yawn, the robot lies down. Deep sleep 10 seconds later. A charger connected within these 10 seconds cancels the sleep. |
| Voltage below 2.5 V | No battery is connected. No reaction to the charge. |
| The owner is away for 20 minutes | Sleep: screen off, servos relaxed, no sound. |
| The owner is away for 180 minutes | Deep sleep. |

A touch, a shake, a lift, a bump, a clap, a shout, the owner appearing in front of the radar and the fake button bring the robot out of normal sleep. A touch on the head brings it out of deep sleep. After the touch the firmware boots again and the honeymoon starts from the beginning.

The robot notices a low charge by a voltage that stays below 3.50 V for three seconds. If it is busy at that moment, the sleepy state begins as soon as it is free. It leaves this state at a voltage above 3.65 V or on the charger.

The command «Уложить спать» (put to sleep) from the panel gives normal sleep. Deep sleep comes 180 minutes after the owner has left.

Every 10 minutes the robot in deep sleep wakes by itself for a few seconds. It stays silent and does not move: it checks the battery and listens to the radar. If a person is in front of the radar, the robot boots without the chirp and without a honeymoon. If nobody is there or there is no radar, it goes back to sleep.

With an empty battery the robot checks the charge once an hour. Until the battery is charged above 3.45 V, it goes back to sleep without a sound.

Both sleep times are set on the Settings tab.
