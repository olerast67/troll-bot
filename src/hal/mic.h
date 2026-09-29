#pragma once
// Troll Bot — MAX4466 electret mic on ADC1. Sampled in short bursts every 10 ms; we only
// need an envelope: claps (sharp spike then quiet), shouting (sustained loud), talking.
#include <Arduino.h>
#include "config.h"

namespace troll {

class Mic {
 public:
  void begin();
  void update(uint32_t now);                        // 100 Hz
  // Call INSTEAD of update() while the robot itself makes noise (buzzer, speaker, motors,
  // servos): nothing is sampled, envelope / peak read 0, clap / loud / talking are dropped and
  // their timers restart afterwards. "silent" keeps its value: our own noise is not the room.
  void mute(uint32_t now);
  uint16_t envelope() const { return env_; }        // smoothed peak-to-peak
  uint16_t peak() const { return peak_; }           // last burst peak-to-peak
  bool takeClap();                                  // true once per detected clap
  bool loud() const { return loud_; }               // shouting right now
  bool talking() const { return talking_; }         // sustained speech-level sound
  bool silent() const { return silent_; }           // below talk level for MIC_QUIET_MS
  uint32_t silentSince() const { return silentSince_; }

 private:
  uint16_t env_ = 0, peak_ = 0;
  bool     loud_ = false, talking_ = false, silent_ = true, clap_ = false;
  uint32_t loudSince_ = 0, talkSince_ = 0, silentSince_ = 0, lastSpike_ = 0, lastClapAt_ = 0;
  uint16_t prevEnv_ = 0;
};

}  // namespace troll
