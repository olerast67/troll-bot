#pragma once
// Troll Bot — AudioEngine: implements IAudio on top of Buzzer + Speaker. Owns the audio task
// (core 0). play() enqueues; the task decides: wav on the speaker if the file exists, else a
// buzzer imitation. tone() always goes to the buzzer and can overlap a wav.
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include "config.h"
#include "core/types.h"
#include "core/robot_api.h"
#include "buzzer.h"
#include "speaker.h"

namespace troll {

class AudioEngine : public IAudio {
 public:
  void begin(Buzzer& buzzer, Speaker& speaker, bool enabled, float volume);
  void startTask();

  // IAudio
  void play(Sound s, bool interrupt = false) override;
  void tone(uint16_t hz, uint16_t ms) override;
  void stop() override;
  bool busy() const override { return busy_; }
  void setVolume(float v) override;

  void setEnabled(bool on) { enabled_ = on; }
  bool enabled() const { return enabled_; }
  // Which sounds have a wav on the filesystem (web panel).
  bool hasWav(Sound s) const;
  bool speakerOk() const { return speaker_ != nullptr && speaker_->ok(); }
  // Buzzer imitation for a sound; exposed for tests of the tables.
  static const ToneStep* buzzerPattern(Sound s, uint8_t& count);

 private:
  // kind 0 sound, 1 tone, 2 stop. gen: the stop generation the request was made in — a
  // stop() or an interrupting play() bumps it, and the task drops requests from older
  // generations, so "stop" really flushes what was queued before it.
  struct Req { Sound sound; uint16_t hz; uint16_t ms; bool interrupt; uint8_t kind; uint16_t gen; };
  static void taskEntry(void* self);
  void loop();
  void playSound(Sound s);
  void handle(const Req& r);
  bool enqueue(const Req& r, bool flushIfFull);
  uint16_t bumpGen();

  Buzzer*  buzzer_ = nullptr;
  Speaker* speaker_ = nullptr;
  QueueHandle_t q_ = nullptr;
  TaskHandle_t  task_ = nullptr;
  volatile bool busy_ = false, enabled_ = true;
  volatile uint16_t gen_ = 0;
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  float volume_ = 0.6f;
};

}  // namespace troll
