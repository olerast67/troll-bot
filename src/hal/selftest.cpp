// Troll Bot — self-test, see selftest.h.
//
// Threading: run() lives in its own task (core 0, low priority) and may block. It reads the
// sensors through SensorHub::snapshot() and the diagnostic accessors, and moves the body only
// through the thread-safe entry points of MotionController / AudioEngine / Face. The brain is
// paused through the CommandBus before anything moves. Results are copied under mtx_.
#include "selftest.h"
#include <Wire.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <esp_system.h>
#include <soc/gpio_reg.h>
#include <stdarg.h>
#include <math.h>
#include "diag.h"
#include "event_bus.h"
#include "sensors.h"
#include "motion.h"
#include "servos.h"
#include "face.h"
#include "audio.h"
#include "web/wifi_mgr.h"

#ifndef TROLL_FW_VERSION
#define TROLL_FW_VERSION "dev"
#endif

namespace troll {

namespace {

constexpr uint32_t kLineWaitMs     = 300;     // a result line may wait this long for the log ring
constexpr uint32_t kSampleMs       = 20;
constexpr uint32_t kImuSamples     = 50;      // 1 s
constexpr uint32_t kCliffSamples   = 15;
constexpr uint32_t kMicRestMs      = 1000;
constexpr uint32_t kQuietMs        = 700;     // mic mute tail after the robot's own noise
constexpr float    kGMin           = 0.90f;
constexpr float    kGMax           = 1.10f;
constexpr float    kGyroNoiseMax   = IMU_STILL_GYRO_DPS;
constexpr uint16_t kAdcMax         = 4095;
constexpr uint32_t kFlashWantBytes = 16u * 1024u * 1024u;
constexpr uint8_t  kI2cFirst       = 0x08;
constexpr uint8_t  kI2cLast        = 0x77;
constexpr uint8_t  kPcaAllCall     = 0x70;    // the PCA9685 also answers here (ALLCALL is on)
constexpr uint16_t kToneHz[3]      = {1000, 2000, 3000};
constexpr uint16_t kToneMs         = 200;

const char* const kModuleNames[] = {
    "board", "fs", "power", "i2c", "imu", "tof", "cliff", "touch", "mic", "radar",
    "display", "buzzer", "speaker", "servos", "motors", "wifi",
};
static_assert(sizeof(kModuleNames) / sizeof(kModuleNames[0]) == (size_t)StModule::_Count,
              "kModuleNames is out of sync with enum StModule");

const char* const kPadNames[TOUCH_COUNT] = {"head", "back", "nose"};
const char* const kCliffNames[CLIFF_COUNT] = {"fl", "fr", "rear"};
const char* const kServoNames[SERVO_COUNT] = {"head", "paw", "jaw", "ear_l", "ear_r", "tail"};

// Centre of the mechanical range of every servo, degrees.
const float kServoCentre[SERVO_COUNT] = {
    (float)SRV_HEAD_CENTER,
    (float)(SRV_PAW_RETRACTED + SRV_PAW_EXTENDED) * 0.5f,
    (float)(SRV_JAW_CLOSED + SRV_JAW_OPEN) * 0.5f,
    (float)(SRV_EAR_DOWN + SRV_EAR_UP) * 0.5f,
    (float)(SRV_EAR_DOWN + SRV_EAR_UP) * 0.5f,
    (float)SRV_TAIL_CENTER,
};

const char* resetName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:   return "power_on";
    case ESP_RST_EXT:       return "reset_pin";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "int_watchdog";
    case ESP_RST_TASK_WDT:  return "task_watchdog";
    case ESP_RST_WDT:       return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep_sleep";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_SDIO:      return "sdio";
    case ESP_RST_USB:       return "usb";
    case ESP_RST_JTAG:      return "jtag";
    default:                return "unknown";
  }
}

inline void sleepMs(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

// ---- wav check: RIFF/WAVE, PCM 16-bit mono at AUDIO_SAMPLE_RATE, a data chunk that is not empty
enum class Wav : uint8_t { Missing, Ok, Bad };

inline uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

Wav checkWav(const char* path) {
  if (!LittleFS.exists(path)) return Wav::Missing;
  fs::File f = LittleFS.open(path, "r");
  if (!f || f.isDirectory()) return Wav::Missing;
  uint8_t h[16];
  if (f.read(h, 12) != 12 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0) return Wav::Bad;
  bool fmtOk = false;
  for (uint8_t chunk = 0; chunk < 16; chunk++) {
    if (f.read(h, 8) != 8) return Wav::Bad;
    const uint32_t size = le32(h + 4);
    if (memcmp(h, "fmt ", 4) == 0) {
      uint8_t fmt[16];
      if (size < 16 || f.read(fmt, 16) != 16) return Wav::Bad;
      fmtOk = le16(fmt) == 1 && le16(fmt + 2) == 1 && le32(fmt + 4) == (uint32_t)AUDIO_SAMPLE_RATE &&
              le16(fmt + 14) == 16;
      if (!fmtOk) return Wav::Bad;
      if (!f.seek(f.position() + (size - 16) + (size & 1u))) return Wav::Bad;
    } else if (memcmp(h, "data", 4) == 0) {
      return (fmtOk && size >= 2) ? Wav::Ok : Wav::Bad;
    } else if (!f.seek(f.position() + size + (size & 1u))) {
      return Wav::Bad;
    }
  }
  return Wav::Bad;
}

// Appends to a bounded string; silently stops when it is full.
void appendf(char* buf, size_t cap, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
void appendf(char* buf, size_t cap, const char* fmt, ...) {
  const size_t used = strlen(buf);
  if (used + 1 >= cap) return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf + used, cap - used, fmt, ap);
  va_end(ap);
}

}  // namespace

// ================================================================ names

const char* SelfTest::moduleName(StModule m) {
  const size_t i = (size_t)m;
  return i < (size_t)StModule::_Count ? kModuleNames[i] : "?";
}

int SelfTest::moduleFromName(const char* n) {
  if (n == nullptr || *n == 0) return -1;
  for (uint8_t i = 0; i < (uint8_t)StModule::_Count; i++) {
    if (strcasecmp(n, kModuleNames[i]) == 0) return i;
  }
  return -1;
}

const char* SelfTest::verdictName(StVerdict v) {
  switch (v) {
    case StVerdict::Pass:  return "PASS";
    case StVerdict::Fail:  return "FAIL";
    case StVerdict::Skip:  return "SKIP";
    case StVerdict::Check: return "CHECK";
    default:               return "NONE";
  }
}

const char* SelfTest::startName(Start s) {
  switch (s) {
    case Start::Ok:       return "started";
    case Start::Busy:     return "already_running";
    case Start::Updating: return "firmware_update_running";
    default:              return "not_ready";
  }
}

const char* SelfTest::resetReason() { return resetName(esp_reset_reason()); }

// ================================================================ lifecycle

void SelfTest::begin(const SelfTestDeps& deps) {
  d_ = deps;
  if (mtx_ == nullptr) mtx_ = xSemaphoreCreateMutex();
  if (tm_ == nullptr) tm_ = new Telemetry();
  if (mtx_ == nullptr || tm_ == nullptr) log_e("selftest: allocation failed");
}

SelfTest::Start SelfTest::start(uint32_t mask, bool forceMotors) {
  if (mtx_ == nullptr || tm_ == nullptr || d_.sensors == nullptr || d_.motion == nullptr ||
      d_.audio == nullptr || d_.face == nullptr || d_.cfg == nullptr) {
    return Start::NotReady;
  }
  mask &= kEverything;
  if (mask == 0) return Start::NotReady;
  if (d_.updating != nullptr && d_.updating()) return Start::Updating;

  if (xSemaphoreTake(mtx_, pdMS_TO_TICKS(50)) != pdTRUE) return Start::Busy;
  if (running_) {
    xSemaphoreGive(mtx_);
    return Start::Busy;
  }
  running_ = true;
  mask_ = mask;
  force_ = forceMotors;
  // Reset in place: the report is a few kilobytes, too much for a temporary on the stack of
  // the task that asked (async_tcp, console).
  for (StResult& r : rep_.results) {
    r.verdict = StVerdict::None;
    r.detail[0] = 0;
    r.hint = "";
    r.hintRu = "";
  }
  rep_.pass = rep_.fail = rep_.skip = rep_.check = 0;
  rep_.current = -1;
  rep_.prompt = "";
  rep_.promptRu = "";
  rep_.aborted = "";
  rep_.running = true;
  rep_.runId = ++runs_;
  rep_.mask = mask;
  xSemaphoreGive(mtx_);

  if (xTaskCreatePinnedToCore(taskEntry, "selftest", TASK_SELFTEST_STACK, this, TASK_PRIO_SELFTEST,
                              nullptr, CORE_NETWORK) != pdPASS) {
    log_e("selftest: task creation failed");
    xSemaphoreTake(mtx_, portMAX_DELAY);
    running_ = false;
    rep_.running = false;
    rep_.aborted = "no_task";
    xSemaphoreGive(mtx_);
    return Start::NotReady;
  }
  return Start::Ok;
}

bool SelfTest::report(StReport& out) {
  if (mtx_ == nullptr) return false;
  if (xSemaphoreTake(mtx_, pdMS_TO_TICKS(30)) != pdTRUE) return false;
  out = rep_;
  xSemaphoreGive(mtx_);
  return true;
}

void SelfTest::taskEntry(void* self) {
  static_cast<SelfTest*>(self)->run();
  vTaskDelete(nullptr);
}

// ================================================================ helpers

void SelfTest::setPrompt(StModule m, const char* en, const char* ru) {
  xSemaphoreTake(mtx_, portMAX_DELAY);
  rep_.current = (int8_t)m;
  rep_.prompt = en;
  rep_.promptRu = ru;
  xSemaphoreGive(mtx_);
}

void SelfTest::result(StModule m, StVerdict v, const char* hint, const char* hintRu,
                      const char* fmt, ...) {
  char detail[sizeof(StResult::detail)];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(detail, sizeof(detail), fmt, ap);
  va_end(ap);

  xSemaphoreTake(mtx_, portMAX_DELAY);
  StResult& r = rep_.results[(uint8_t)m];
  r.verdict = v;
  memcpy(r.detail, detail, sizeof(r.detail));
  r.hint = hint;
  r.hintRu = hintRu;
  rep_.prompt = "";
  rep_.promptRu = "";
  switch (v) {
    case StVerdict::Pass:  rep_.pass++; break;
    case StVerdict::Fail:  rep_.fail++; break;
    case StVerdict::Skip:  rep_.skip++; break;
    case StVerdict::Check: rep_.check++; break;
    default: break;
  }
  xSemaphoreGive(mtx_);

  diag.printfLong(kLineWaitMs, "[SELFTEST] %s %s %s ; %s", moduleName(m), verdictName(v), detail, hint);
}

bool SelfTest::pauseBrain(bool& wasPaused) {
  telemetryShare.read(*tm_);
  wasPaused = tm_->paused;
  if (wasPaused) return true;
  Command c;
  c.id = CmdId::Pause;
  c.arg = 1;
  if (!commands.post(c)) return false;
  const uint32_t t0 = millis();
  while (millis() - t0 < (uint32_t)SELFTEST_PAUSE_WAIT_MS) {
    sleepMs(50);
    telemetryShare.read(*tm_);
    if (tm_->paused) return true;
  }
  return false;
}

void SelfTest::resumeBrain() {
  Command c;
  c.id = CmdId::Pause;
  c.arg = 0;
  for (uint8_t i = 0; i < 5; i++) {
    if (commands.post(c)) return;
    sleepMs(50);
  }
  log_e("selftest: could not resume the brain, type `brain on`");
}

// The microphone is muted while the robot makes noise and a moment after.
void SelfTest::waitQuiet(uint32_t maxMs) {
  const uint32_t t0 = millis();
  while (millis() - t0 < maxMs && (d_.audio->busy() || d_.motion->gestureBusy())) sleepMs(kSampleMs);
  sleepMs(kQuietMs);
}

// ================================================================ the run

void SelfTest::run() {
  diag.printfLong(kLineWaitMs, "[SELFTEST] START run=%lu modules=0x%05lx force=%d",
                  (unsigned long)runs_, (unsigned long)mask_, force_ ? 1 : 0);
  bool wasPaused = false;
  const bool paused = pauseBrain(wasPaused);
  const char* aborted = "";
  if (!paused) {
    aborted = "brain_not_paused";
  } else {
    sleepMs(300);                       // the abort choreography of a prank settles
    using Fn = void (SelfTest::*)();
    static const Fn kTests[(uint8_t)StModule::_Count] = {
        &SelfTest::testBoard,   &SelfTest::testFs,     &SelfTest::testPower,   &SelfTest::testI2c,
        &SelfTest::testImu,     &SelfTest::testTof,    &SelfTest::testCliff,   &SelfTest::testTouch,
        &SelfTest::testMic,     &SelfTest::testRadar,  &SelfTest::testDisplay, &SelfTest::testBuzzer,
        &SelfTest::testSpeaker, &SelfTest::testServos, &SelfTest::testMotors,  &SelfTest::testWifi,
    };
    for (uint8_t i = 0; i < (uint8_t)StModule::_Count; i++) {
      if ((mask_ & (1u << i)) == 0) continue;
      if (d_.updating != nullptr && d_.updating()) {
        aborted = "firmware_update_running";
        break;
      }
      setPrompt((StModule)i, "", "");
      (this->*kTests[i])();
    }
    d_.motion->stop();
    if (!wasPaused) resumeBrain();
  }

  xSemaphoreTake(mtx_, portMAX_DELAY);
  rep_.running = false;
  rep_.current = -1;
  rep_.prompt = "";
  rep_.promptRu = "";
  rep_.aborted = aborted;
  const unsigned pass = rep_.pass, fail = rep_.fail, skip = rep_.skip, check = rep_.check;
  running_ = false;
  xSemaphoreGive(mtx_);

  if (aborted[0] != 0) {
    diag.printfLong(kLineWaitMs, "[SELFTEST] SUMMARY pass=%u fail=%u skip=%u check=%u aborted=%s", pass,
                    fail, skip, check, aborted);
  } else {
    diag.printfLong(kLineWaitMs, "[SELFTEST] SUMMARY pass=%u fail=%u skip=%u check=%u", pass, fail, skip,
                    check);
  }
}

// ================================================================ modules

void SelfTest::testBoard() {
  const uint32_t flash = ESP.getFlashChipSize();
  const uint32_t psram = ESP.getPsramSize();
  const esp_reset_reason_t rr = esp_reset_reason();
  const bool crashed = rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT ||
                       rr == ESP_RST_WDT;

  StVerdict v = StVerdict::Pass;
  const char* hint = "ok";
  const char* ru = "";
  if (psram == 0) {
    v = StVerdict::Fail;
    hint = "no PSRAM: the board must be an ESP32-S3 N16R8 (8 MB octal PSRAM), check the module marking";
    ru = "Нет PSRAM. Нужна плата ESP32-S3 N16R8, проверь маркировку модуля.";
  } else if (flash < kFlashWantBytes) {
    v = StVerdict::Fail;
    hint = "flash is smaller than 16 MB: the board must be an ESP32-S3 N16R8";
    ru = "Флеш меньше 16 МБ. Нужна плата ESP32-S3 N16R8.";
  } else if (rr == ESP_RST_BROWNOUT) {
    v = StVerdict::Fail;
    hint = "the last reset was a brownout: the supply sagged, check the battery, the 5 V converter and the wiring of servos and motors";
    ru = "Прошлый сброс случился из-за просадки питания. Проверь батарею, преобразователь 5 В и проводку сервоприводов и моторов.";
  } else if (crashed) {
    v = StVerdict::Fail;
    hint = "the firmware crashed or hung before this boot: save the log lines printed before [BOOT]";
    ru = "Перед этим запуском прошивка упала или зависла. Сохрани журнал по USB.";
  }
  result(StModule::Board, v, hint, ru,
         "chip=%s rev=%u cores=%u cpu_mhz=%u flash_mb=%u psram_kb=%u psram_free_kb=%u heap_free_kb=%u "
         "heap_min_kb=%u reset=%s fw=%s",
         ESP.getChipModel(), (unsigned)ESP.getChipRevision(), (unsigned)ESP.getChipCores(),
         (unsigned)ESP.getCpuFreqMHz(), (unsigned)(flash / (1024u * 1024u)), (unsigned)(psram / 1024u),
         (unsigned)(ESP.getFreePsram() / 1024u), (unsigned)(ESP.getFreeHeap() / 1024u),
         (unsigned)(ESP.getMinFreeHeap() / 1024u), resetName(rr), TROLL_FW_VERSION);
}

void SelfTest::testFs() {
  if (!d_.fsMounted) {
    result(StModule::Fs, StVerdict::Fail,
           "LittleFS is not mounted: flash the filesystem image (pio run -e esp32s3 -t uploadfs)",
           "Файловая система не подключилась. Прошей образ со звуками командой uploadfs.",
           "mounted=0");
    return;
  }
  char missing[96] = {0}, bad[64] = {0};
  unsigned ok = 0, nMissing = 0, nBad = 0;
  for (uint8_t i = (uint8_t)Sound::Scream; i < (uint8_t)Sound::_Count; i++) {
    char path[48];
    snprintf(path, sizeof(path), "%s/%s.wav", AUDIO_DIR, soundName((Sound)i));
    switch (checkWav(path)) {
      case Wav::Ok:
        ok++;
        break;
      case Wav::Missing:
        nMissing++;
        appendf(missing, sizeof(missing), "%s%s", missing[0] ? "," : "", soundName((Sound)i));
        break;
      case Wav::Bad:
        nBad++;
        appendf(bad, sizeof(bad), "%s%s", bad[0] ? "," : "", soundName((Sound)i));
        break;
    }
  }
  StVerdict v = StVerdict::Pass;
  const char* hint = "ok";
  const char* ru = "";
  if (nBad > 0) {
    v = StVerdict::Fail;
    hint = "a wav is not PCM 16-bit mono 16 kHz: regenerate the sounds (python tools/gen_sounds.py) and run uploadfs";
    ru = "Часть звуков в неверном формате. Нужен WAV 16 кГц, моно, 16 бит. Сгенерируй звуки заново и прошей uploadfs.";
  } else if (ok == 0) {
    v = StVerdict::Fail;
    hint = "no wav files: run python tools/gen_sounds.py, then pio run -e esp32s3 -t uploadfs";
    ru = "Звуковых файлов нет. Запусти tools/gen_sounds.py и прошей uploadfs.";
  } else if (nMissing > 0) {
    hint = "some wavs are missing: the buzzer imitates those sounds";
    ru = "Части звуков нет, вместо них играет пищалка.";
  }
  result(StModule::Fs, v, hint, ru,
         "mounted=1 total_kb=%u used_kb=%u wav_ok=%u wav_missing=%u wav_bad=%u missing=%s bad=%s",
         (unsigned)(LittleFS.totalBytes() / 1024u), (unsigned)(LittleFS.usedBytes() / 1024u), ok,
         nMissing, nBad, missing[0] ? missing : "-", bad[0] ? bad : "-");
}

void SelfTest::testPower() {
  const SensorSnapshot s = d_.sensors->snapshot();
  const bool present = d_.sensors->batteryPresent();
  const unsigned rail = (unsigned)((REG_READ(GPIO_OUT_REG) >> PIN_PERIPH_EN) & 1u);

  StVerdict v = StVerdict::Pass;
  const char* hint = "ok";
  const char* ru = "";
  if (rail == 0) {
    v = StVerdict::Fail;
    hint = "the peripheral rail pin is low: the modules are not powered";
    ru = "Линия питания модулей выключена, модули без питания.";
  } else if (!present) {
    v = StVerdict::Skip;
    hint = "no battery on the divider (USB only, battery switch off or divider not wired to GPIO 1)";
    ru = "Батарея не измеряется. Робот питается от USB, выключатель батареи выключен или делитель не подключён к GPIO 1.";
  } else if (s.vbat < VBAT_LOW && !s.charging) {
    hint = "the battery is low: charge it before testing servos and motors";
    ru = "Батарея почти разряжена. Заряди её перед проверкой сервоприводов и моторов.";
  }
  result(StModule::Power, v, hint, ru, "vbat=%.2f pct=%u present=%d charging=%d rail_pin=%u rail=%u",
         (double)s.vbat, (unsigned)s.battPct, present ? 1 : 0, s.charging ? 1 : 0,
         (unsigned)PIN_PERIPH_EN, rail);
}

void SelfTest::testI2c() {
  bool imu = false, tof = false, pca = false;
  char extra[64] = {0};
  unsigned found = 0;
  for (uint8_t a = kI2cFirst; a <= kI2cLast; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() != 0) continue;
    found++;
    if (a == I2C_ADDR_MPU6050) imu = true;
    else if (a == I2C_ADDR_VL53L0X) tof = true;
    else if (a == I2C_ADDR_PCA9685) pca = true;
    else if (a == kPcaAllCall) { /* the PCA9685 all-call address */ }
    else appendf(extra, sizeof(extra), "%s0x%02x", extra[0] ? "," : "", (unsigned)a);
    sleepMs(1);
  }
  StVerdict v = StVerdict::Pass;
  const char* hint = "ok";
  const char* ru = "";
  if (found == 0) {
    v = StVerdict::Fail;
    hint = "nothing answers on the bus: check SDA (GPIO 8), SCL (GPIO 9), the 3.3 V rail and GND";
    ru = "На шине никто не отвечает. Проверь SDA на GPIO 8, SCL на GPIO 9, питание 3,3 В и землю.";
  } else if (!imu || !tof || !pca) {
    v = StVerdict::Fail;
    hint = "a module marked =0 does not answer: check its SDA, SCL, power and GND wires";
    ru = "Модуль с отметкой =0 не отвечает. Проверь его провода SDA, SCL, питание и землю.";
  } else if (extra[0] != 0) {
    hint = "an address nobody expects answers too: another device shares the bus";
    ru = "На шине отвечает лишний адрес. К ней подключено ещё какое-то устройство.";
  }
  result(StModule::I2c, v, hint, ru, "mpu6050@0x%02x=%d vl53l0x@0x%02x=%d pca9685@0x%02x=%d unexpected=%s",
         (unsigned)I2C_ADDR_MPU6050, imu ? 1 : 0, (unsigned)I2C_ADDR_VL53L0X, tof ? 1 : 0,
         (unsigned)I2C_ADDR_PCA9685, pca ? 1 : 0, extra[0] ? extra : "-");
}

void SelfTest::testImu() {
  if (!d_.sensors->imuOk()) {
    result(StModule::Imu, StVerdict::Skip, "MPU6050 not found on the bus, see the i2c line",
           "Гироскоп MPU6050 не найден на шине, смотри строку i2c.", "found=0");
    return;
  }
  float sum[3] = {0, 0, 0}, sq[3] = {0, 0, 0}, gsum = 0;
  bool still = true;
  for (uint32_t i = 0; i < kImuSamples; i++) {
    const SensorSnapshot s = d_.sensors->snapshot();
    const float g[3] = {s.gx, s.gy, s.gz};
    for (uint8_t k = 0; k < 3; k++) {
      sum[k] += g[k];
      sq[k] += g[k] * g[k];
    }
    gsum += sqrtf(s.ax * s.ax + s.ay * s.ay + s.az * s.az);
    still = still && s.still;
    sleepMs(kSampleMs);
  }
  const float n = (float)kImuSamples;
  float noise = 0;
  for (uint8_t k = 0; k < 3; k++) {
    const float mean = sum[k] / n;
    const float var = sq[k] / n - mean * mean;
    const float sd = var > 0 ? sqrtf(var) : 0;
    if (sd > noise) noise = sd;
  }
  const float gmag = gsum / n;
  float bx = 0, by = 0, bz = 0;
  d_.sensors->imuBias(bx, by, bz);
  const SensorSnapshot s = d_.sensors->snapshot();

  StVerdict v = StVerdict::Pass;
  const char* hint = "ok";
  const char* ru = "";
  if (!still) {
    v = StVerdict::Check;
    hint = "the robot moved during the measurement: put it on the desk, hands off, and repeat `selftest imu`";
    ru = "Робот двигался во время измерения. Поставь его на стол, убери руки и повтори проверку.";
  } else if (gmag < kGMin || gmag > kGMax) {
    v = StVerdict::Fail;
    hint = "|g| is outside 0.9..1.1 at rest: the accelerometer is faulty or the chip is not an MPU6050";
    ru = "Ускорение в покое вне 0,9..1,1 g. Акселерометр неисправен или это не MPU6050.";
  } else if (noise > kGyroNoiseMax) {
    v = StVerdict::Fail;
    hint = "the gyro is noisy at rest: check the power of the MPU6050 and keep it away from the motors";
    ru = "Гироскоп шумит в покое. Проверь питание MPU6050 и убери его подальше от моторов.";
  }
  result(StModule::Imu, v, hint, ru,
         "g=%.3f ax=%.2f ay=%.2f az=%.2f gyro_noise_dps=%.2f bias_x=%.2f bias_y=%.2f bias_z=%.2f "
         "heading=%.1f still=%d",
         (double)gmag, (double)s.ax, (double)s.ay, (double)s.az, (double)noise, (double)bx, (double)by,
         (double)bz, (double)s.heading, still ? 1 : 0);
}

void SelfTest::testTof() {
  if (!d_.sensors->tofOk()) {
    result(StModule::Tof, StVerdict::Skip, "VL53L0X not found on the bus, see the i2c line",
           "Дальномер VL53L0X не найден на шине, смотри строку i2c.", "found=0");
    return;
  }
  uint16_t lo = 0xFFFF, hi = 0;
  for (uint8_t i = 0; i < 25; i++) {
    const SensorSnapshot s = d_.sensors->snapshot();
    if (s.tofMm < lo) lo = s.tofMm;
    if (s.tofMm > hi) hi = s.tofMm;
    sleepMs(kSampleMs);
  }
  const SensorSnapshot s = d_.sensors->snapshot();
  const bool nothing = lo >= TOF_NONE_MM;
  result(StModule::Tof, StVerdict::Pass,
         nothing ? "nothing in range: hold a hand 10 cm in front of the robot and type `sensors`" : "ok",
         nothing ? "В поле зрения пусто. Поднеси ладонь на 10 см и посмотри значение на вкладке датчиков." : "",
         "mm=%u min=%u max=%u ok=1 object=%d", (unsigned)s.tofMm, (unsigned)lo, (unsigned)hi,
         s.objectAhead ? 1 : 0);
}

void SelfTest::testCliff() {
#if !HAS_CLIFF
  result(StModule::Cliff, StVerdict::Skip, "lite: the Lite robot has no edge sensors",
         "В версии Lite датчиков края нет.", "reason=lite");
  return;
#else
  uint16_t lo[CLIFF_COUNT], hi[CLIFF_COUNT];
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    lo[i] = 0xFFFF;
    hi[i] = 0;
  }
  for (uint32_t k = 0; k < kCliffSamples; k++) {
    const SensorSnapshot s = d_.sensors->snapshot();
    for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
      if (s.cliffRaw[i] < lo[i]) lo[i] = s.cliffRaw[i];
      if (s.cliffRaw[i] > hi[i]) hi[i] = s.cliffRaw[i];
    }
    sleepMs(kSampleMs);
  }
  const SensorSnapshot s = d_.sensors->snapshot();
  CliffSensors& c = d_.sensors->cliff();
  bool stuck = false, uncal = false;
  char detail[sizeof(StResult::detail)] = {0};
  for (uint8_t i = 0; i < CLIFF_COUNT; i++) {
    if (hi[i] == 0 || lo[i] >= kAdcMax) stuck = true;
    if (!c.calibrated(i)) uncal = true;
    appendf(detail, sizeof(detail), "%s%s_raw=%u %s_base=%u %s_thr=%u %s_edge=%d", i ? " " : "",
            kCliffNames[i], (unsigned)s.cliffRaw[i], kCliffNames[i], (unsigned)c.baseline(i),
            kCliffNames[i], (unsigned)c.threshold(i), kCliffNames[i], s.cliff[i] ? 1 : 0);
  }
  appendf(detail, sizeof(detail), " fault=%d", d_.sensors->cliffFault() ? 1 : 0);

  StVerdict v = StVerdict::Pass;
  const char* hint = "ok";
  const char* ru = "";
  if (stuck) {
    v = StVerdict::Fail;
    hint = "a sensor reads 0 or 4095 all the time: it is unplugged, unpowered or its A0 wire floats (GPIO 4, 5, 6)";
    ru = "Датчик всё время показывает 0 или 4095. Он отключён, без питания или провод A0 висит в воздухе. Пины GPIO 4, 5, 6.";
  } else if (uncal) {
    v = StVerdict::Check;
    hint = "a sensor has no threshold (thr=0): put the robot on the desk with all three sensors over it and type `cal cliff`";
    ru = "У датчика нет порога. Поставь робота на стол всеми тремя датчиками и запусти калибровку края.";
  } else if (s.cliff[0] || s.cliff[1] || s.cliff[2]) {
    v = StVerdict::Check;
    hint = "a sensor reports an edge (edge=1): fine in the hand or over the desk edge, wrong on the desk";
    ru = "Датчик видит край. В руках или над краем стола это нормально, на столе так быть не должно.";
  }
  result(StModule::Cliff, v, hint, ru, "%s", detail);
#endif
}

void SelfTest::testTouch() {
  static const char* const kAskEn[TOUCH_COUNT] = {"touch the HEAD pad now", "touch the BACK pad now",
                                                  "touch the NOSE pad now"};
  static const char* const kAskRu[TOUCH_COUNT] = {"Коснись площадки на голове", "Коснись площадки на спине",
                                                  "Коснись площадки на носу"};
  TouchPads& t = d_.sensors->touch();
  char detail[sizeof(StResult::detail)] = {0};
  appendf(detail, sizeof(detail), "pct=%u", (unsigned)t.thresholdPct());
  bool dead = false, stuck = false;
  unsigned touched = 0;

  for (uint8_t i = 0; i < TOUCH_COUNT; i++) {
    const uint32_t base = t.baseline(i);
    const SensorSnapshot first = d_.sensors->snapshot();
    uint32_t peak = first.touchRaw[i];
    bool hit = false;
    if (peak == 0) {
      dead = true;                       // the touch peripheral returns nothing for this pin
    } else if (first.touch[i]) {
      stuck = true;                      // "touched" before anybody was asked to touch
    } else {
      setPrompt(StModule::Touch, kAskEn[i], kAskRu[i]);
      diag.printfLong(kLineWaitMs, "[SELFTEST] touch WAIT pad=%s timeout_s=%u ; %s", kPadNames[i],
                      (unsigned)(SELFTEST_TOUCH_WAIT_MS / 1000), kAskEn[i]);
      const uint32_t t0 = millis();
      while (millis() - t0 < (uint32_t)SELFTEST_TOUCH_WAIT_MS) {
        const SensorSnapshot s = d_.sensors->snapshot();
        if (s.touchRaw[i] > peak) peak = s.touchRaw[i];
        if (s.touch[i]) {
          hit = true;
          sleepMs(100);                  // the finger settles: take the real peak
          const SensorSnapshot s2 = d_.sensors->snapshot();
          if (s2.touchRaw[i] > peak) peak = s2.touchRaw[i];
          break;
        }
        sleepMs(kSampleMs);
      }
    }
    if (hit) touched++;
    const long rise = base > 0 ? (long)(((int64_t)peak - (int64_t)base) * 100 / (int64_t)base) : 0;
    appendf(detail, sizeof(detail), " %s_raw=%lu %s_base=%lu %s_peak=%lu %s_rise_pct=%ld %s_touched=%d",
            kPadNames[i], (unsigned long)first.touchRaw[i], kPadNames[i], (unsigned long)base,
            kPadNames[i], (unsigned long)peak, kPadNames[i], rise, kPadNames[i], hit ? 1 : 0);
  }

  StVerdict v = StVerdict::Pass;
  const char* hint = "ok";
  const char* ru = "";
  if (dead) {
    v = StVerdict::Fail;
    hint = "a pad reads 0: the touch pin is shorted to GND or not a touch pin (GPIO 10, 11, 12)";
    ru = "Площадка показывает 0. Пин замкнут на землю или выбран не сенсорный пин. Нужны GPIO 10, 11, 12.";
  } else if (stuck) {
    v = StVerdict::Fail;
    hint = "a pad reads as touched with nobody touching it: type `cal touch` with hands off, or raise the touch threshold";
    ru = "Площадка считает, что её трогают, хотя никто не касался. Запусти калибровку касания без рук или подними порог.";
  } else if (touched < TOUCH_COUNT) {
    v = StVerdict::Check;
    hint = "a pad marked touched=0 did not react: nobody touched it, its wire is off, or the rise is below the threshold (see rise_pct against pct)";
    ru = "Площадка с отметкой touched=0 не сработала. Её не коснулись, провод отпал или подъём ниже порога.";
  }
  result(StModule::Touch, v, hint, ru, "%s", detail);
}

void SelfTest::testMic() {
  waitQuiet(2000);
  uint32_t envSum = 0, n = 0;
  uint16_t restPeak = 0;
  const uint32_t t0 = millis();
  while (millis() - t0 < kMicRestMs) {
    const SensorSnapshot s = d_.sensors->snapshot();
    envSum += s.micEnvelope;
    n++;
    if (s.micPeak > restPeak) restPeak = s.micPeak;
    sleepMs(10);
  }
  const unsigned restEnv = n ? (unsigned)(envSum / n) : 0;

  static const char* const kAskEn = "clap your hands once near the robot";
  static const char* const kAskRu = "Хлопни в ладоши рядом с роботом";
  setPrompt(StModule::Mic, kAskEn, kAskRu);
  diag.printfLong(kLineWaitMs, "[SELFTEST] mic WAIT timeout_s=%u ; %s", (unsigned)(SELFTEST_CLAP_WAIT_MS / 1000),
                  kAskEn);
  uint16_t clapPeak = 0;
  bool clap = false;
  const uint32_t t1 = millis();
  while (millis() - t1 < (uint32_t)SELFTEST_CLAP_WAIT_MS) {
    const SensorSnapshot s = d_.sensors->snapshot();
    if (s.micPeak > clapPeak) clapPeak = s.micPeak;
    if (s.micPeak >= MIC_CLAP_THRESHOLD) {
      clap = true;
      break;
    }
    sleepMs(5);
  }

  StVerdict v = StVerdict::Pass;
  const char* hint = "ok";
  const char* ru = "";
  if (restPeak == 0 && clapPeak == 0) {
    v = StVerdict::Fail;
    hint = "the microphone reads a flat line: OUT is not on GPIO 7, or the module has no power";
    ru = "Микрофон выдаёт ровную линию. Выход OUT не на GPIO 7 или модуль без питания.";
  } else if (restEnv > MIC_TALK_THRESHOLD) {
    v = StVerdict::Check;
    hint = "the envelope at rest is above the talk threshold: a noisy room, or turn the gain trimmer of the MAX4466 down";
    ru = "В тишине уровень выше порога речи. В комнате шумно или усиление MAX4466 выкручено слишком сильно.";
  } else if (!clap) {
    v = StVerdict::Check;
    hint = "no clap was heard: clap louder and closer, or turn the gain trimmer of the MAX4466 up (see clap_peak against clap_threshold)";
    ru = "Хлопок не услышан. Хлопни громче и ближе или прибавь усиление на MAX4466.";
  }
  result(StModule::Mic, v, hint, ru, "rest_env=%u rest_peak=%u clap_peak=%u clap_threshold=%u clap=%d",
         restEnv, (unsigned)restPeak, (unsigned)clapPeak, (unsigned)MIC_CLAP_THRESHOLD, clap ? 1 : 0);
}

void SelfTest::testRadar() {
  const SensorSnapshot s = d_.sensors->snapshot();
  const unsigned long frames = (unsigned long)d_.sensors->radarFrames();
  if (!s.radarOk) {
    result(StModule::Radar, StVerdict::Skip,
           "no frames from the LD2410C: check radar TX to GPIO 21, radar RX to GPIO 47, 5 V and GND; "
           "without a radar the robot guesses the owner's presence from touch and sound",
           "Радар LD2410C молчит. Проверь TX радара на GPIO 21, RX радара на GPIO 47, питание 5 В и землю.",
           "frames=%lu ok=0", frames);
    return;
  }
  result(StModule::Radar, StVerdict::Pass, "ok", "", "frames=%lu ok=1 present=%d moving=%d dist_cm=%u energy=%u",
         frames, s.ownerPresent ? 1 : 0, s.ownerMoving ? 1 : 0, (unsigned)s.ownerDistCm,
         (unsigned)s.ownerEnergy);
}

void SelfTest::testDisplay() {
  if (!d_.face->ok()) {
    result(StModule::Display, StVerdict::Fail,
           "the display driver did not start (no sprite memory): see the board line for PSRAM",
           "Драйвер экрана не запустился, не хватило памяти. Смотри строку board.", "driver=0");
    return;
  }
  static const char* const kAskEn =
      "look at the screen: red corner top left, green top right, blue bottom left, yellow bottom "
      "right, a white frame and the word TEST";
  static const char* const kAskRu =
      "Посмотри на экран. Углы: красный слева сверху, зелёный справа сверху, синий слева снизу, "
      "жёлтый справа снизу. Белая рамка и слово TEST в центре.";
  d_.face->testPattern((uint16_t)SELFTEST_DISPLAY_MS);
  setPrompt(StModule::Display, kAskEn, kAskRu);
  sleepMs(SELFTEST_DISPLAY_MS * 3 / 5);
  result(StModule::Display, StVerdict::Check, kAskEn, kAskRu, "driver=1 w=%u h=%u pattern_ms=%u",
         (unsigned)TFT_W, (unsigned)TFT_H, (unsigned)SELFTEST_DISPLAY_MS);
}

void SelfTest::testBuzzer() {
  static const char* const kAskEn = "you should have heard three beeps, each higher than the one before";
  static const char* const kAskRu = "Должны прозвучать три писка, каждый выше предыдущего.";
  const bool wasEnabled = d_.audio->enabled();
  d_.audio->setEnabled(true);
  setPrompt(StModule::Buzzer, kAskEn, kAskRu);
  for (uint8_t i = 0; i < 3; i++) {
    d_.audio->tone(kToneHz[i], kToneMs);
    sleepMs(kToneMs + 150);
  }
  const uint32_t t0 = millis();
  while (d_.audio->busy() && millis() - t0 < 2000) sleepMs(kSampleMs);
  d_.audio->setEnabled(wasEnabled);
  result(StModule::Buzzer, StVerdict::Check, kAskEn, kAskRu, "pin=%u tones_hz=%u,%u,%u sound_setting=%d",
         (unsigned)PIN_BUZZER, (unsigned)kToneHz[0], (unsigned)kToneHz[1], (unsigned)kToneHz[2],
         wasEnabled ? 1 : 0);
}

void SelfTest::testSpeaker() {
  if (!d_.audio->speakerOk()) {
    result(StModule::Speaker, StVerdict::Fail, "the I2S driver did not start: see the log lines of the boot",
           "Драйвер I2S не запустился. Посмотри журнал загрузки.", "i2s=0");
    return;
  }
  if (!d_.audio->hasWav(Sound::Notification)) {
    result(StModule::Speaker, StVerdict::Skip,
           "no /sounds/notification.wav: run pio run -e esp32s3 -t uploadfs, then repeat",
           "Нет файла notification.wav. Прошей uploadfs и повтори проверку.", "i2s=1 wav=0");
    return;
  }
  static const char* const kAskEn =
      "you should have heard a phone notification from the speaker (a clean ding, not the buzzer)";
  static const char* const kAskRu =
      "Из динамика должен прозвучать звук уведомления телефона. Это чистый звон, а не писк пищалки.";
  const bool wasEnabled = d_.audio->enabled();
  d_.audio->setEnabled(true);
  setPrompt(StModule::Speaker, kAskEn, kAskRu);
  d_.audio->play(Sound::Notification, true);
  sleepMs(300);
  const uint32_t t0 = millis();
  while (d_.audio->busy() && millis() - t0 < 4000) sleepMs(kSampleMs);
  d_.audio->setEnabled(wasEnabled);
  result(StModule::Speaker, StVerdict::Check, kAskEn, kAskRu, "i2s=1 wav=1 volume=%.2f sound_setting=%d",
         (double)d_.cfg->volume, wasEnabled ? 1 : 0);
}

void SelfTest::testServos() {
  if (d_.servos == nullptr || !d_.servos->ok()) {
    result(StModule::Servos, StVerdict::Skip, "PCA9685 not found on the bus, see the i2c line",
           "Плата сервоприводов PCA9685 не найдена на шине, смотри строку i2c.", "pca9685=0");
    return;
  }
#if HAS_PAW && HAS_JAW && HAS_TAIL
  static const char* const kAskEn =
      "each servo moved a little and came back, in this order: head, paw, jaw, left ear, right "
      "ear, tail; one that did not move is unplugged or on the wrong channel";
  static const char* const kAskRu =
      "Каждый сервопривод должен чуть повернуться и вернуться. Порядок: голова, лапа, челюсть, "
      "левое ухо, правое ухо, хвост. Если какой-то не шевельнулся, он отключён или стоит не в том канале.";
#else
  static const char* const kAskEn =
      "each servo moved a little and came back, in this order: head (channel 0), left ear (3), "
      "right ear (4); one that did not move is unplugged or on the wrong channel";
  static const char* const kAskRu =
      "Каждый сервопривод должен чуть повернуться и вернуться. Порядок: голова (канал 0), "
      "левое ухо (3), правое ухо (4). Если какой-то не шевельнулся, он отключён или стоит не в том канале.";
#endif
  setPrompt(StModule::Servos, kAskEn, kAskRu);
  const float swing = (float)SELFTEST_SERVO_SWING_DEG;
  unsigned present = 0;
  for (uint8_t ch = 0; ch < SERVO_COUNT; ch++) {
    if (!SRV_PRESENT(ch)) continue;           // Lite: channels 1, 2 and 5 are empty
    ++present;
    diag.printfLong(kLineWaitMs, "[SELFTEST] servos WAIT channel=%u name=%s ; watch this servo",
                    (unsigned)ch, kServoNames[ch]);
    const float c = kServoCentre[ch];
    const float steps[4] = {c, c + swing, c - swing, c};
    for (float deg : steps) {
      d_.motion->rawServo(ch, deg);
      sleepMs(SELFTEST_SERVO_STEP_MS);
    }
  }
  d_.motion->relax();                   // neutral pose, then limp
  sleepMs(700);
  result(StModule::Servos, StVerdict::Check, kAskEn, kAskRu, "pca9685=1 channels=%u swing_deg=%u",
         present, (unsigned)SELFTEST_SERVO_SWING_DEG);
}

void SelfTest::testMotors() {
#if !HAS_WHEELS
  result(StModule::Motors, StVerdict::Skip, "lite: the Lite robot has no wheels",
         "В версии Lite колёс нет.", "reason=lite");
  return;
#else
  const SensorSnapshot s = d_.sensors->snapshot();
  if (!d_.cfg->wheelsEnabled) {
    result(StModule::Motors, StVerdict::Skip, "the wheels are switched off in the settings",
           "Колёса выключены в настройках.", "wheels_setting=0");
    return;
  }
  if (!s.lifted && !force_) {
    result(StModule::Motors, StVerdict::Skip,
           "the robot is not lifted: hold it in the air so that all three edge sensors see nothing, "
           "then repeat `selftest motors`; `selftest motors force` runs the test on the desk",
           "Робот стоит на столе. Подними его, чтобы все три датчика края видели пустоту, и повтори проверку.",
           "lifted=0 force=0");
    return;
  }
  static const char* const kAskEn =
      "the wheels turned one after another: left forward, left back, right forward, right back; a "
      "wheel that turned the wrong way needs MOTOR_LEFT_INVERT / MOTOR_RIGHT_INVERT in config.h or "
      "swapped motor wires";
  static const char* const kAskRu =
      "Колёса должны были повернуться по очереди: левое вперёд, левое назад, правое вперёд, правое "
      "назад. Если колесо крутилось не туда, поменяй местами провода мотора.";
  setPrompt(StModule::Motors, kAskEn, kAskRu);
  static const char* const kStepNames[4] = {"left_forward", "left_back", "right_forward", "right_back"};
  const float d = SELFTEST_MOTOR_DUTY;
  const float l[4] = {d, -d, 0, 0};
  const float r[4] = {0, 0, d, -d};
  unsigned done = 0;
  for (uint8_t i = 0; i < 4; i++) {
    diag.printfLong(kLineWaitMs, "[SELFTEST] motors WAIT step=%s ms=%u ; watch the wheels", kStepNames[i],
                    (unsigned)SELFTEST_MOTOR_MS);
    if (d_.motion->testWheels(l[i], r[i], (uint16_t)SELFTEST_MOTOR_MS)) done++;
    sleepMs(SELFTEST_MOTOR_MS + 400);
  }
  d_.motion->stop();
  if (done < 4) {
    result(StModule::Motors, StVerdict::Skip,
           "the wheels are locked: they are switched off or a firmware update is running",
           "Колёса заблокированы. Они выключены или идёт обновление прошивки.",
           "lifted=%d force=%d steps=%u", s.lifted ? 1 : 0, force_ ? 1 : 0, done);
    return;
  }
  result(StModule::Motors, StVerdict::Check, kAskEn, kAskRu, "lifted=%d force=%d steps=%u duty=%.2f ms=%u",
         s.lifted ? 1 : 0, force_ ? 1 : 0, done, (double)SELFTEST_MOTOR_DUTY, (unsigned)SELFTEST_MOTOR_MS);
#endif
}

void SelfTest::testWifi() {
  const wifi_mode_t mode = WiFi.getMode();
  const char* modeName = mode == WIFI_MODE_STA ? "sta" : mode == WIFI_MODE_AP ? "ap" :
                         mode == WIFI_MODE_APSTA ? "ap+sta" : "off";
  const bool up = d_.wifi != nullptr && d_.wifi->connected();
  const bool ap = d_.wifi != nullptr && d_.wifi->apMode();
  const bool haveSsid = d_.cfg->wifiSsid[0] != 0;
  const bool timeOk = d_.wifi != nullptr && d_.wifi->timeValid();
  const String ip = d_.wifi != nullptr ? d_.wifi->ip() : String("");
  const String apName = d_.wifi != nullptr ? d_.wifi->apSsid() : String("");

  StVerdict v = StVerdict::Pass;
  const char* hint = "ok";
  const char* ru = "";
  if (mode == WIFI_MODE_NULL) {
    v = StVerdict::Fail;
    hint = "the radio is off";
    ru = "Радиомодуль выключен.";
  } else if (haveSsid && !up) {
    v = StVerdict::Fail;
    hint = "the saved network is not reachable: wrong password, 5 GHz only network, or the router is too far";
    ru = "Сохранённая сеть недоступна. Неверный пароль, сеть только на 5 ГГц или роутер далеко.";
  } else if (!haveSsid) {
    hint = "no network saved: connect to the access point named in ap_name and open http://192.168.4.1";
    ru = "Сеть не задана. Подключись к точке доступа робота и открой http://192.168.4.1.";
  } else if (!timeOk) {
    hint = "connected, the clock is not set yet: quiet hours are off until NTP answers";
    ru = "Сеть есть, время ещё не получено. До ответа NTP тихие часы не действуют.";
  }
  result(StModule::Wifi, v, hint, ru,
         "mode=%s ssid=%s connected=%d rssi=%d ip=%s ap=%d ap_name=%s host=%s.local time_valid=%d hour=%u",
         modeName, haveSsid ? d_.cfg->wifiSsid : "-", up ? 1 : 0, up ? (int)WiFi.RSSI() : 0,
         ip.length() ? ip.c_str() : "-", ap ? 1 : 0, apName.length() ? apName.c_str() : "-",
         d_.cfg->hostname, timeOk ? 1 : 0, timeOk ? (unsigned)d_.wifi->localHour() : 0u);
}

}  // namespace troll
