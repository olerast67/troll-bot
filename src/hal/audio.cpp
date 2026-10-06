// Troll Bot — AudioEngine: the IAudio implementation and the audio task (core 0).
//
// Every IAudio call returns at once: it drops a Req into a FreeRTOS queue. The audio task
// waits on the queue (5 ms timeout), ticks the buzzer sequencer on every pass and serialises
// sound requests: a sound is not started while the buzzer is still playing the previous one,
// and a wav blocks the task until it ends or is aborted. stop() and an interrupting play()
// set the speaker's abort flag directly (the task may be inside a wav) and bump the stop
// generation, so older queued requests are discarded when they reach the head of the queue.
#include "audio.h"
#include <freertos/task.h>
#include <stdio.h>

namespace troll {

namespace {

constexpr uint8_t  kReqSound   = 0;
constexpr uint8_t  kReqTone    = 1;
constexpr uint8_t  kReqStop    = 2;
constexpr uint32_t kQueueLen   = 8;
constexpr uint32_t kIdleWaitMs = 5;
constexpr size_t   kPathLen    = 48;
constexpr uint8_t  kMaxSteps   = 24;     // Buzzer::seq_ capacity

bool validSound(Sound s) { return s != Sound::None && s < Sound::_Count; }

void soundPath(Sound s, char* out, size_t n) {
  snprintf(out, n, "%s/%s.wav", AUDIO_DIR, soundName(s));
}

// ---------------------------------------------------------------- buzzer imitations
// One table entry per Sound, in enum order. Wav-backed sounds keep an imitation too: it is
// what plays when the file is missing or the speaker is down.
const ToneStep kBeep[]          = {{3000, 60}};
const ToneStep kChirpUp[]       = {{1500, 60}, {2200, 60}, {3000, 90}};
const ToneStep kChirpDown[]     = {{3000, 60}, {2200, 60}, {1500, 90}};
const ToneStep kSmokeDetector[] = {{3200, 50}};
const ToneStep kAlarm[]         = {{2500, 120}, {3000, 120}, {2500, 120}, {3000, 120},
                                   {2500, 120}, {3000, 120}, {2500, 120}, {3000, 120},
                                   {2500, 120}, {3000, 120}, {2500, 120}, {3000, 120}};
const ToneStep kTick[]          = {{4000, 10}};
const ToneStep kPurr[]          = {{120, 80}, {0, 40}, {120, 80}, {0, 40}, {120, 80}, {0, 40},
                                   {120, 80}, {0, 40}, {120, 80}, {0, 40}, {120, 80}, {0, 40}};
const ToneStep kRaspberry[]     = {{90, 60}, {85, 60}, {80, 60}, {75, 60}, {70, 60}, {65, 60}, {60, 90}};
const ToneStep kScream[]        = {{4000, 40}, {3720, 40}, {3440, 40}, {3160, 40}, {2880, 40},
                                   {2600, 40}, {2320, 40}, {2040, 40}, {1760, 40}, {1500, 40}};
const ToneStep kHehe[]          = {{1800, 70}, {0, 50}, {1600, 70}, {0, 50}, {1800, 70}};
const ToneStep kEvilLaugh[]     = {{1400, 120}, {0, 60}, {1250, 120}, {0, 60}, {1100, 120}, {0, 60},
                                   {950, 120},  {0, 60}, {800, 140},  {0, 60}, {650, 200}};
const ToneStep kSnort[]         = {{300, 80}, {0, 60}, {300, 80}};
const ToneStep kSigh[]          = {{900, 100}, {840, 100}, {780, 100}, {720, 100},
                                   {660, 100}, {600, 100}, {550, 100}, {500, 140}};
const ToneStep kYawn[]          = {{500, 120}, {600, 120}, {700, 120}, {800, 120}, {900, 160},
                                   {750, 120}, {600, 120}, {500, 120}, {400, 180}};
const ToneStep kGrowl[]         = {{150, 50}, {0, 20}, {150, 50}, {0, 20}, {150, 50}, {0, 20},
                                   {150, 50}, {0, 20}, {150, 50}, {0, 20}, {150, 50}, {0, 20},
                                   {150, 50}, {0, 20}, {150, 50}, {0, 20}};
const ToneStep kNotification[]  = {{2000, 90}, {0, 40}, {2600, 140}};
const ToneStep kSadTrombone[]   = {{466, 300}, {0, 30}, {440, 300}, {0, 30},
                                   {415, 300}, {0, 30}, {392, 450}};
const ToneStep kFart[]          = {{110, 60}, {0, 15}, {110, 60}, {0, 15}, {110, 60}, {0, 15},
                                   {110, 60}, {0, 15}, {110, 60}, {0, 15}, {110, 60}, {0, 15},
                                   {110, 60}, {0, 15}, {110, 60}, {0, 15}};
const ToneStep kStatic[]        = {{4500, 8}, {0, 23}, {3900, 6}, {0, 11}, {5200, 9}, {0, 31},
                                   {4100, 5}, {0, 17}, {4800, 7}, {0, 9},  {3600, 6}, {0, 27},
                                   {5000, 8}, {0, 13}, {4300, 5}, {0, 19}};
const ToneStep kBlaBla[]        = {{700, 80}, {0, 20}, {900, 80}, {0, 20}, {700, 80}, {0, 20},
                                   {900, 80}, {0, 20}, {700, 80}, {0, 20}, {900, 80}};
const ToneStep kMeow[]          = {{1200, 80}, {1350, 80}, {1500, 80}, {1600, 120},
                                   {1450, 80}, {1300, 80}, {1150, 80}, {1000, 140}};
// "Jingle bells, jingle bells, jingle all the way": E E E, E E E, E G C D E.
const ToneStep kJingle[]        = {{1319, 150}, {0, 50}, {1319, 150}, {0, 50}, {1319, 300}, {0, 100},
                                   {1319, 150}, {0, 50}, {1319, 150}, {0, 50}, {1319, 300}, {0, 100},
                                   {1319, 150}, {0, 50}, {1568, 150}, {0, 50}, {1047, 200}, {0, 50},
                                   {1175, 100}, {0, 50}, {1319, 500}};

struct Pattern {
  const ToneStep* steps;
  uint8_t         count;
};

#define TROLL_PAT(a) { a, (uint8_t)(sizeof(a) / sizeof(a[0])) }

const Pattern kPatterns[] = {
  {nullptr, 0},                 // None
  TROLL_PAT(kBeep),             // Beep
  TROLL_PAT(kChirpUp),          // ChirpUp
  TROLL_PAT(kChirpDown),        // ChirpDown
  TROLL_PAT(kSmokeDetector),    // SmokeDetector
  TROLL_PAT(kAlarm),            // Alarm
  TROLL_PAT(kTick),             // Tick
  TROLL_PAT(kPurr),             // Purr
  TROLL_PAT(kRaspberry),        // Raspberry
  TROLL_PAT(kScream),           // Scream
  TROLL_PAT(kHehe),             // Hehe
  TROLL_PAT(kEvilLaugh),        // EvilLaugh
  TROLL_PAT(kSnort),            // Snort
  TROLL_PAT(kSigh),             // Sigh
  TROLL_PAT(kYawn),             // Yawn
  TROLL_PAT(kGrowl),            // Growl
  TROLL_PAT(kNotification),     // Notification
  TROLL_PAT(kSadTrombone),      // SadTrombone
  TROLL_PAT(kFart),             // Fart
  TROLL_PAT(kStatic),           // Static
  TROLL_PAT(kBlaBla),           // BlaBla
  TROLL_PAT(kMeow),             // Meow
  TROLL_PAT(kJingle),           // Jingle
};
#undef TROLL_PAT

static_assert(sizeof(kPatterns) / sizeof(kPatterns[0]) == (size_t)Sound::_Count,
              "buzzer pattern table must cover every Sound");
static_assert(sizeof(kAlarm) / sizeof(kAlarm[0]) <= kMaxSteps, "Alarm pattern too long");
static_assert(sizeof(kGrowl) / sizeof(kGrowl[0]) <= kMaxSteps, "Growl pattern too long");
static_assert(sizeof(kFart) / sizeof(kFart[0]) <= kMaxSteps, "Fart pattern too long");
static_assert(sizeof(kStatic) / sizeof(kStatic[0]) <= kMaxSteps, "Static pattern too long");
static_assert(sizeof(kJingle) / sizeof(kJingle[0]) <= kMaxSteps, "Jingle pattern too long");
static_assert(sizeof(kPurr) / sizeof(kPurr[0]) <= kMaxSteps, "Purr pattern too long");

}  // namespace

// ---------------------------------------------------------------- setup

void AudioEngine::begin(Buzzer& buzzer, Speaker& speaker, bool enabled, float volume) {
  buzzer_ = &buzzer;
  speaker_ = &speaker;
  enabled_ = enabled;
  setVolume(volume);
  if (q_ == nullptr) q_ = xQueueCreate(kQueueLen, sizeof(Req));
  if (q_ == nullptr) log_e("audio: queue allocation failed — sound disabled");
}

void AudioEngine::startTask() {
  if (task_ != nullptr || q_ == nullptr || buzzer_ == nullptr || speaker_ == nullptr) return;
  if (xTaskCreatePinnedToCore(taskEntry, "audio", TASK_AUDIO_STACK, this, TASK_PRIO_AUDIO, &task_,
                              CORE_NETWORK) != pdPASS) {
    task_ = nullptr;
    log_e("audio: task creation failed");
  }
}

void AudioEngine::taskEntry(void* self) {
  static_cast<AudioEngine*>(self)->loop();
  vTaskDelete(nullptr);
}

// ---------------------------------------------------------------- IAudio (any task)

void AudioEngine::play(Sound s, bool interrupt) {
  if (!validSound(s) || q_ == nullptr) return;
  Req r{};
  r.kind = kReqSound;
  r.sound = s;
  r.interrupt = interrupt;
  if (interrupt) {
    r.gen = bumpGen();                 // everything queued before this is now stale
    speaker_->abort();                 // the task may be inside a wav: cut it between chunks
  } else {
    r.gen = gen_;
  }
  enqueue(r, interrupt);
}

void AudioEngine::tone(uint16_t hz, uint16_t ms) {
  if (q_ == nullptr || ms == 0) return;
  Req r{};
  r.kind = kReqTone;
  r.hz = hz;
  r.ms = ms;
  r.gen = gen_;
  enqueue(r, false);
}

void AudioEngine::stop() {
  if (q_ == nullptr) return;
  Req r{};
  r.kind = kReqStop;
  r.gen = bumpGen();
  speaker_->abort();
  enqueue(r, true);
}

void AudioEngine::setVolume(float v) {
  volume_ = clampf(v, 0.0f, 1.0f);
  if (speaker_ != nullptr) speaker_->setVolume(volume_);
}

bool AudioEngine::hasWav(Sound s) const {
  if (!validSound(s) || speaker_ == nullptr) return false;
  char path[kPathLen];
  soundPath(s, path, sizeof(path));
  return speaker_->exists(path);
}

const ToneStep* AudioEngine::buzzerPattern(Sound s, uint8_t& count) {
  const size_t i = (size_t)s;
  if (i == 0 || i >= (size_t)Sound::_Count) {
    count = 0;
    return nullptr;
  }
  count = kPatterns[i].count;
  return kPatterns[i].steps;
}

uint16_t AudioEngine::bumpGen() {
  portENTER_CRITICAL(&mux_);
  const uint16_t g = (uint16_t)(gen_ + 1);
  gen_ = g;
  portEXIT_CRITICAL(&mux_);
  return g;
}

bool AudioEngine::enqueue(const Req& r, bool flushIfFull) {
  busy_ = true;                        // visible to the brain at once; the task clears it when idle
  if (xQueueSend(q_, &r, 0) == pdTRUE) return true;
  if (!flushIfFull) {
    log_d("audio: queue full, request kind %u dropped", (unsigned)r.kind);
    return false;
  }
  // A stop / interrupt made everything already queued stale, so nothing of value is lost.
  xQueueReset(q_);
  if (xQueueSend(q_, &r, 0) == pdTRUE) return true;
  log_w("audio: queue unavailable, stop request dropped");
  return false;
}

// ---------------------------------------------------------------- audio task

void AudioEngine::loop() {
  Req r;
  for (;;) {
    if (xQueuePeek(q_, &r, pdMS_TO_TICKS(kIdleWaitMs)) == pdTRUE) {
      const bool stale = (r.kind != kReqStop) && (r.gen != gen_);
      const bool waitForBuzzer = !stale && r.kind == kReqSound && !r.interrupt && buzzer_->busy();
      if (waitForBuzzer) {
        // The queue serialises sounds: let the current buzzer pattern finish first.
        vTaskDelay(pdMS_TO_TICKS(kIdleWaitMs));
      } else {
        xQueueReceive(q_, &r, 0);
        if (!stale) {
          busy_ = true;
          handle(r);                   // a wav blocks here until it ends or is aborted
        }
      }
    }
    buzzer_->update(millis());
    busy_ = speaker_->playing() || buzzer_->busy() || uxQueueMessagesWaiting(q_) > 0;
  }
}

void AudioEngine::handle(const Req& r) {
  switch (r.kind) {
    case kReqStop:
      buzzer_->stop();
      speaker_->abort();
      break;
    case kReqTone:
      if (enabled_) buzzer_->tone(r.hz, r.ms);
      break;
    case kReqSound:
      if (r.interrupt) {
        buzzer_->stop();
        speaker_->abort();
      }
      playSound(r.sound);
      break;
    default:
      break;
  }
}

void AudioEngine::playSound(Sound s) {
  if (!enabled_) return;               // sound switched off: the request is consumed silently
  if (speaker_->ok() && hasWav(s)) {
    char path[kPathLen];
    soundPath(s, path, sizeof(path));
    if (speaker_->play(path)) return;
    log_w("audio: %s failed, buzzer imitation instead", path);
  }
  uint8_t n = 0;
  const ToneStep* steps = buzzerPattern(s, n);
  if (steps != nullptr && n > 0) buzzer_->play(steps, n);
}

}  // namespace troll
