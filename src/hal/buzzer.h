#pragma once
// Troll Bot — passive buzzer on LEDC. Non-blocking tone sequences, ticked by the audio task.
#include <Arduino.h>
#include "config.h"

namespace troll {

struct ToneStep {
  uint16_t hz;    // 0 = rest
  uint16_t ms;
};

class Buzzer {
 public:
  void begin();
  void tone(uint16_t hz, uint16_t ms);                       // single note, replaces current
  void play(const ToneStep* steps, uint8_t count);           // sequence (copied), replaces current
  void stop();
  bool busy() const { return busy_; }
  void update(uint32_t now);                                 // call ≥ 100 Hz

 private:
  void apply(uint16_t hz);                                   // drive the pin: tone or rest

  ToneStep seq_[24];
  uint8_t  n_ = 0, i_ = 0;
  uint32_t stepAt_ = 0;
  bool     busy_ = false;
  bool     attached_ = false;
};

}  // namespace troll
