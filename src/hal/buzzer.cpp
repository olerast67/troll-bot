// Troll Bot — passive buzzer on LEDC (Arduino-ESP32 3.x pin-based API).
//
// A tone sequence is copied into seq_ and advanced by update(now). Nothing here blocks:
// play() / tone() start the first step immediately and return, update() moves on to the
// next step when its time is up. All methods are called from the audio task only.
#include "buzzer.h"
#include <string.h>

namespace troll {

namespace {
constexpr uint32_t kInitHz   = 2000;   // ledcWriteTone() retunes the timer for every note
constexpr uint8_t  kDutyBits = 10;     // ledcWriteTone() drives a 10-bit 50 % duty
}  // namespace

void Buzzer::begin() {
  if (attached_) return;
  attached_ = ledcAttach(PIN_BUZZER, kInitHz, kDutyBits);
  if (!attached_) {
    log_e("buzzer: ledcAttach(GPIO %d) failed — no beeps", PIN_BUZZER);
    return;
  }
  ledcWrite(PIN_BUZZER, 0);
  log_i("buzzer on GPIO %d", PIN_BUZZER);
}

void Buzzer::apply(uint16_t hz) {
  if (!attached_) return;
  if (hz == 0) {
    ledcWrite(PIN_BUZZER, 0);                     // rest: output low
  } else if (ledcWriteTone(PIN_BUZZER, hz) == 0) {
    ledcWrite(PIN_BUZZER, 0);                     // timer refused the frequency: stay silent
  }
}

void Buzzer::tone(uint16_t hz, uint16_t ms) {
  const ToneStep step{hz, ms};
  play(&step, 1);
}

void Buzzer::play(const ToneStep* steps, uint8_t count) {
  if (steps == nullptr || count == 0) {
    stop();
    return;
  }
  constexpr uint8_t kMaxSteps = sizeof(seq_) / sizeof(seq_[0]);
  if (count > kMaxSteps) count = kMaxSteps;
  memcpy(seq_, steps, count * sizeof(ToneStep));
  n_ = count;
  i_ = 0;
  stepAt_ = millis();
  busy_ = true;
  apply(seq_[0].hz);
}

void Buzzer::stop() {
  apply(0);
  busy_ = false;
  n_ = 0;
  i_ = 0;
}

void Buzzer::update(uint32_t now) {
  if (!busy_) return;
  // Walk through every step whose time has passed: a late tick may skip a short rest, and the
  // timeline stays exact because each step starts at the previous step's scheduled end.
  while ((int32_t)(now - stepAt_) >= (int32_t)seq_[i_].ms) {
    stepAt_ += seq_[i_].ms;
    if (++i_ >= n_) {
      stop();
      return;
    }
    apply(seq_[i_].hz);
  }
}

}  // namespace troll
