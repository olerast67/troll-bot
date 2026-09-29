#pragma once
// Troll Bot — MAX98357A on I2S (Arduino-ESP32 3.x ESP_I2S.h). Streams 16 kHz mono 16-bit
// WAV files from LittleFS in chunks, so playback can be aborted between chunks.
#include <Arduino.h>
#include "config.h"

namespace troll {

class Speaker {
 public:
  bool begin();                         // LittleFS mounted already; false if I2S init fails
  bool ok() const { return ok_; }
  // Blocking: streams the file to I2S. Returns false if the file is missing or I2S is down.
  // Checks the abort flag between chunks. Called from the audio task only.
  bool play(const char* path);
  void abort() { abort_ = true; }
  bool playing() const { return playing_; }
  void setVolume(float v);              // 0..1, applied in software
  bool exists(const char* path) const;

 private:
  void writeSilence(uint32_t ms);       // zeros to the DMA so the amp settles without a click

  bool  ok_ = false;
  volatile bool abort_ = false, playing_ = false;
  float volume_ = 0.6f;
  void* i2s_ = nullptr;                 // I2SClass*
  int16_t* buf_ = nullptr;              // one chunk of samples, in PSRAM
};

}  // namespace troll
