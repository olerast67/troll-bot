#pragma once
// Troll Bot — hardware configuration for ESP32-S3-DevKitC-1 N16R8.
// Every pin and every tunable constant lives here. Modules never hard-code numbers.
//
// Pin budget notes (S3 N16R8):
//   GPIO 26..37  taken by flash / octal PSRAM — never use.
//   GPIO 0, 3, 45, 46 are strapping pins — GPIO 0 is a plain input (BOOT button), GPIO 3 is the
//   peripheral power enable with a pull-down.
//   GPIO 19, 20 native USB (serial console) — keep free.
//   GPIO 43, 44 UART0 — keep free.
//   GPIO 1..10 ADC1 + touch, GPIO 11..14 ADC2 + touch. ADC2 is unusable while Wi-Fi is on,
//   so every analog input sits on ADC1 (1..10).

// ---------------------------------------------------------------- build variant
// One code base, two robots on the same board. Build with -DTROLL_LITE=1 for the Lite version
// (no chassis: no wheels, no edge sensors, no paw, jaw or tail; head and two ears only).
// Every module checks the HAS_* flags below, never TROLL_LITE itself, so a third variant is one
// more block here and nothing else.
#ifndef TROLL_LITE
#define TROLL_LITE 0
#endif
#if TROLL_LITE
#define TROLL_VARIANT_NAME "lite"
#define HAS_WHEELS 0   // N20 motors + DRV8833, maneuvers, the wheel safety layer
#define HAS_CLIFF  0   // TCRT5000 edge sensors; without them "lifted" comes from the IMU alone
#define HAS_PAW    0   // servo channel SRV_PAW
#define HAS_JAW    0   // servo channel SRV_JAW
#define HAS_TAIL   0   // servo channel SRV_TAIL
#else
#define TROLL_VARIANT_NAME "full"
#define HAS_WHEELS 1
#define HAS_CLIFF  1
#define HAS_PAW    1
#define HAS_JAW    1
#define HAS_TAIL   1
#endif

// ---------------------------------------------------------------- I2C bus
// IMU, ToF and the PCA9685 servo driver share one bus.
#define PIN_I2C_SDA        8
#define PIN_I2C_SCL        9
#define I2C_FREQ_HZ        400000
#define I2C_ADDR_MPU6050   0x68
#define I2C_ADDR_PCA9685   0x40
#define I2C_ADDR_VL53L0X   0x29

// ---------------------------------------------------------------- Display 128x128 SPI
// Default panel: 1.44" ST7735S (128x128). Build with -DTROLL_PANEL_SSD1351 for the 1.5" OLED.
// Backlight pin is tied to 3V3 on the module; "screen off" is drawn black.
#define PIN_TFT_SCK        40
#define PIN_TFT_MOSI       41
#define PIN_TFT_CS         42
#define PIN_TFT_DC         39
#define PIN_TFT_RST        38
#define TFT_W              128
#define TFT_H              128
#define TFT_SPI_HZ         40000000   // drop to 27000000 if the picture tears
#define TFT_ROTATION       0
#define FACE_FPS           30

// ---------------------------------------------------------------- Motors: 2x N20 via DRV8833
// IN/IN mode, slow-decay (brake) PWM for good low-speed torque.
// Lite: no motors. GPIO 15, 16, 17, 18 are free (any role: they are plain GPIO / ADC2).
#if HAS_WHEELS
#define PIN_MOT_AIN1       15   // left motor
#define PIN_MOT_AIN2       16
#define PIN_MOT_BIN1       17   // right motor
#define PIN_MOT_BIN2       18
#endif
#define MOTOR_PWM_HZ       20000
#define MOTOR_PWM_BITS     8
#define MOTOR_LEFT_INVERT  0    // flip if the robot drives backwards
#define MOTOR_RIGHT_INVERT 0
#define MOTOR_MIN_DUTY     70   // below this an N20 just hums
#define MOTOR_MAX_DUTY     255
#define MOTION_CM_PER_S    12.0f   // straight-line speed at duty 1.0, used for time-based moves
#define MOTION_DEG_PER_S   180.0f  // spin rate at duty 1.0 (only a fallback, turns use the gyro)
#define CLIFF_BRAKE_MS     100     // active braking (both inputs high) after the cliff guard trips

// ---------------------------------------------------------------- Cliff sensors: 3x TCRT5000 (A0)
// Facing down at the front-left, front-right and rear. More reflection = lower reading,
// void under the sensor = high reading. Thresholds are calibrated once the robot rests on the
// desk. A baseline above 3000 (robot in the hand, sensor over the edge, black surface) is
// rejected: that sensor then reports an edge and the wheels stay blocked in its direction.
//
// Placement (see docs/wiring.md). The guard needs up to 50 ms to react and the wheels need a
// moment to stop, together 10..15 mm at full speed. So:
//   FL / FR  at least CLIFF_SENSOR_LEAD_MM ahead of the wheel contact patch and
//            CLIFF_SENSOR_OUTBOARD_MM outboard of the outer wheel face,
//   REAR     at least CLIFF_SENSOR_LEAD_MM behind the caster contact point.
// Lite: no edge sensors. GPIO 4, 5, 6 are free (ADC1 + touch capable). CLIFF_COUNT stays 3
// because SensorSnapshot::cliff[] is shared by both variants; the fields read false.
#if HAS_CLIFF
#define PIN_CLIFF_FL       4
#define PIN_CLIFF_FR       5
#define PIN_CLIFF_REAR     6
#endif
#define CLIFF_COUNT        3
#define CLIFF_MARGIN_PCT   35     // edge = baseline + baseline*margin%  (auto-calibration)
#define CLIFF_MIN_DELTA    300    // ...and at least this many ADC counts above baseline
#define CLIFF_DEBOUNCE_MS  20
#define CLIFF_SNAPSHOT_MAX_AGE_MS 60   // motion stops the wheels when the sensor snapshot is older
#define CLIFF_SENSOR_LEAD_MM      25   // minimum distance sensor to wheel / caster contact, along the travel
#define CLIFF_SENSOR_OUTBOARD_MM  5    // minimum distance FL / FR stick out past the outer wheel face

// ---------------------------------------------------------------- Microphone MAX4466 (analog)
#define PIN_MIC            7
#define MIC_BURST_SAMPLES  16      // samples per 10 ms burst → peak-to-peak envelope
#define MIC_CLAP_THRESHOLD 900     // envelope spike (ADC counts) for a clap
#define MIC_LOUD_THRESHOLD 600     // sustained envelope for shouting
#define MIC_TALK_THRESHOLD 250     // sustained envelope for talking
#define MIC_QUIET_MS       3000

// ---------------------------------------------------------------- Battery
// 1S LiPo through a 100k/100k divider into ADC1.
#define PIN_VBAT           1
#define VBAT_DIVIDER       2.0f
#define VBAT_FULL          4.15f
#define VBAT_EMPTY         3.30f
#define VBAT_LOW           3.50f
#define VBAT_CRITICAL      3.35f
#define VBAT_ABSENT        2.5f    // below this nothing is connected to the divider (USB only / switch off)
#define VBAT_CHARGING      4.18f   // charger by level; the normal path is the voltage rise, see hal/battery.cpp

// ---------------------------------------------------------------- Touch pads (built-in touch T10..T12)
// Copper tape under the shell. On the S3 the raw value INCREASES when touched.
#define PIN_TOUCH_HEAD     10
#define PIN_TOUCH_BACK     11
#define PIN_TOUCH_NOSE     12
#define TOUCH_COUNT        3
#define TOUCH_THRESHOLD_PCT 130    // touched = raw > baseline * pct / 100
#define TOUCH_DEBOUNCE_MS  40
#define TOUCH_LONG_MS      3000    // "you have been petting me too long"
#define TOUCH_BASELINE_TAU_MS 5000 // slow drift tracking while not touched

// ---------------------------------------------------------------- Buzzer (passive, via NPN)
#define PIN_BUZZER         2

// ---------------------------------------------------------------- Speaker: MAX98357A on I2S
#define PIN_I2S_BCLK       13
#define PIN_I2S_LRC        14
#define PIN_I2S_DOUT       48
#define AUDIO_SAMPLE_RATE  16000
#define AUDIO_DIR          "/sounds"   // LittleFS folder with 16 kHz mono 16-bit WAVs

// ---------------------------------------------------------------- Radar LD2410C on UART1
#define PIN_RADAR_RX       21   // ESP RX  <- radar TX
#define PIN_RADAR_TX       47   // ESP TX  -> radar RX
#define RADAR_BAUD         256000
#define RADAR_TIMEOUT_MS   2000   // no frames for this long = radar absent / owner unknown
#define OWNER_NEAR_CM      120
#define OWNER_FAR_CM       250
#define OWNER_LEFT_MS      15000  // no target for this long = owner left

// ---------------------------------------------------------------- ToF VL53L0X (front)
#define TOF_NONE_MM        8190
#define TOF_OBJECT_MM      110    // something right in front of the paw
#define TOF_LEAN_IN_MM     150    // owner's face close to the robot
#define TOF_HAND_MM        200    // a hand approaching

// ---------------------------------------------------------------- Fake power button
// The devkit BOOT button. Only sampled after boot, so it cannot interfere with flashing.
#define PIN_FAKE_BUTTON    0
#define BUTTON_LONG_MS     1500

// ---------------------------------------------------------------- Servos on PCA9685 (50 Hz)
// Six channels in both variants, so every gesture is written once. Lite populates only the
// head and the two ears: channels 1, 2 and 5 of the PCA9685 stay empty, SRV_PRESENT() says so
// and the motion task never writes them (a gesture that moves the paw simply has no paw).
#define SRV_HEAD           0    // pan, 0 = straight ahead
#define SRV_PAW            1    // front-right paw that pushes things off the desk (Full only)
#define SRV_JAW            2    // (Full only)
#define SRV_EAR_L          3
#define SRV_EAR_R          4
#define SRV_TAIL           5    // (Full only)
#define SERVO_COUNT        6
#define SRV_PRESENT(ch)    ((ch) == SRV_HEAD || (ch) == SRV_EAR_L || (ch) == SRV_EAR_R ||                             ((ch) == SRV_PAW && HAS_PAW) || ((ch) == SRV_JAW && HAS_JAW) ||                             ((ch) == SRV_TAIL && HAS_TAIL))
#define SERVO_PWM_HZ       50
#define SERVO_MIN_US       500
#define SERVO_MAX_US       2500
// Mechanical limits, degrees. Tune to your build.
#define SRV_HEAD_CENTER    90
#define SRV_HEAD_RANGE     70     // ± from center
#define SRV_PAW_RETRACTED  20
#define SRV_PAW_EXTENDED   150
#define SRV_JAW_CLOSED     80
#define SRV_JAW_OPEN       130
#define SRV_EAR_DOWN       40
#define SRV_EAR_UP         130
#define SRV_TAIL_CENTER    90
#define SRV_TAIL_RANGE     50
#define SERVO_RELAX_AFTER_MS 4000 // detach idle servos to stop the buzz and save power

// ---------------------------------------------------------------- IMU thresholds
#define IMU_FREEFALL_G     0.35f
#define IMU_FREEFALL_MS    60
#define IMU_SHAKE_ENERGY   4.0f
#define IMU_SHAKE_DECAY    0.92f
#define IMU_FLIP_ENTER_Z   -0.70f
#define IMU_FLIP_EXIT_Z    -0.40f
#define IMU_BUMP_G         1.8f
#define IMU_STILL_GYRO_DPS 1.5f   // below this the robot is "still" (gyro bias tracking)
#define IMU_GYRO_CAL_SAMPLES 200
// Lift detection without edge sensors (Lite, hal/sensors.cpp): a jolt of |g| on a robot that
// was still a moment ago, followed by motion or a tilt that lasts; put down = still again.
// A robot carried perfectly level and perfectly smoothly is not seen as lifted (no edge sensor
// can tell the difference either; a hand is never that steady in practice).
#define IMU_LIFT_G              0.18f  // |g| deviation that opens a lift candidate
#define IMU_LIFT_TILT_DEG       14.0f  // pitch or roll beyond this while moving = in a hand
#define IMU_LIFT_CONFIRM_MS     350    // candidate must stay "not still" this long
#define IMU_LIFT_CANCEL_MS      300    // candidate still again this long = it was a bump
#define IMU_LIFT_PUTDOWN_MS     800    // lifted and resting upright this long = put down

// ---------------------------------------------------------------- Task layout (FreeRTOS)
#define TASK_SENSORS_HZ    100
#define TASK_MOTION_HZ     50
#define TASK_BRAIN_HZ      50
#define TASK_SENSORS_STACK 6144
#define TASK_MOTION_STACK  5120
#define TASK_FACE_STACK    8192
#define TASK_BRAIN_STACK   8192
#define TASK_AUDIO_STACK   6144
#define TASK_COMMS_STACK   12288
#define TASK_CONSOLE_STACK 8192
#define TASK_SELFTEST_STACK 8192
#define TASK_PRIO_SENSORS  4
#define TASK_PRIO_MOTION   3
#define TASK_PRIO_BRAIN    2
#define TASK_PRIO_FACE     1
#define TASK_PRIO_AUDIO    1
#define TASK_PRIO_COMMS    1
#define TASK_PRIO_CONSOLE  1
#define TASK_PRIO_SELFTEST 1
#define CORE_REALTIME      1   // sensors, motion, brain, face
#define CORE_NETWORK       0   // audio, comms, Wi-Fi

// ---------------------------------------------------------------- Deep sleep
// Peripheral power switch. One GPIO drives the load switches that feed every module (the 5 V
// rail of servos, motors, amplifier and radar, and the 3.3 V rail of sensors and display).
// High = modules powered. In deep sleep the pin is held low, so only the ESP32-S3 module and
// the converters draw current. A 100 k pull-down on the line keeps the modules off while the
// chip is in reset. GPIO 3 is a strapping pin (JTAG source); the pull-down is its safe level.
#define PIN_PERIPH_EN               3
#define PERIPH_POWER_UP_MS          150        // modules need this long after the rail comes up
#define DEEP_SLEEP_WAKE_MS          600000u    // owner away: look around every 10 min
#define DEEP_SLEEP_WAKE_CRITICAL_MS 3600000u   // empty battery: look for the charger every hour
#define DEEP_SLEEP_PARK_MAX_MS      12000      // main waits this long for the goodbye sound
#define DEEP_SLEEP_PROBE_RADAR_MS   3000       // timer wake: listen to the radar this long, silently
#define DEEP_SLEEP_PROBE_HITS       5          // ...and boot when it reports a person this many frames in a row

// ---------------------------------------------------------------- Diagnostics
// Serial console and self-test (hal/console.cpp, hal/selftest.cpp), tagged log lines (hal/diag.cpp).
#define DIAG_RING_BYTES          8192   // tagged log lines waiting for the USB port
#define CONSOLE_LINE_MAX         96     // longest console command
#define CONSOLE_PERIOD_MS        20     // console task period
#define SENSORS_WATCH_MIN_MS     100    // shortest period of `sensors watch`
#define CONSOLE_DRIVE_MAX_MS     2000   // longest `drive` from the console
#define SELFTEST_TOUCH_WAIT_MS   5000   // self-test waits this long for a touch on each pad
#define SELFTEST_CLAP_WAIT_MS    5000   // ...and for a clap
#define SELFTEST_DISPLAY_MS      5000   // the test pattern stays on the screen this long
#define SELFTEST_SERVO_SWING_DEG 10     // each servo moves this far around its centre
#define SELFTEST_SERVO_STEP_MS   350
#define SELFTEST_MOTOR_DUTY      0.20f  // logical duty of the wheel test (MOTOR_MIN_DUTY applies)
#define SELFTEST_MOTOR_MS        300    // each wheel, each direction
#define SELFTEST_PAUSE_WAIT_MS   1500   // how long the self-test waits for the brain to pause

// ---------------------------------------------------------------- Pranks (0.2: Lite set and the New Year pack)
#define CLOCK_COUNT_FROM        10     // clock: the countdown starts here (film mode: 3)
#define CLOCK_COUNT_FILM_FROM   3
#define CLOCK_TICK_MS           1000
#define WHISPER_VOLUME          0.12f  // whisper: speaker volume of the mumbling, 0..1
#define WHISPER_MUMBLES_MIN     3
#define WHISPER_MUMBLES_MAX     5
#define JUDGE_TALK_MS           20000  // judge: the owner has been talking this long (film: 3 s)
#define JUDGE_TALK_FILM_MS      3000
#define JUDGE_SILENCE_RESET_MS  2500   // a pause in the talk longer than this restarts the count
#define GIFT_CAPTION_MS         4000   // gift: the countdown caption stays this long
#define PHONE_VIB_JITTER_MS     40     // Lite phone_vib: head / ear jitter period
#define PHONE_VIB_BUZZ_HZ       140    // ...and the buzzer "vibration" tone

// ---------------------------------------------------------------- Limits
#define MAX_PRANKS         24
#define EVENT_QUEUE_LEN    32
#define COMMAND_QUEUE_LEN  8

// ---------------------------------------------------------------- Identity
#define DEFAULT_HOSTNAME   "troll"
#define AP_SSID_PREFIX     "TROLL-"
// The access point, the panel and OTA share the per-device password, see web/settings_store.h.
