#pragma once
// Troll Bot — HLK-LD2410C 24 GHz presence radar on UART1, 256000 baud.
// We parse the periodic basic report frames ourselves:
//   F4 F3 F2 F1 | len(2) | 02 | AA | state | movDist(2) | movEnergy | statDist(2) | statEnergy | detDist(2) | 55 | 00 | F8 F7 F6 F5
// state: 0 none, 1 moving, 2 stationary, 3 both.
#include <Arduino.h>
#include "config.h"

namespace troll {

class Radar {
 public:
  void begin();
  void update(uint32_t now);                     // drain UART, parse frames
  bool     ok() const { return ok_; }            // frames arriving
  bool     present() const { return present_; }
  bool     moving() const { return moving_; }
  uint16_t distCm() const { return distCm_; }    // nearest of moving/stationary target
  uint8_t  energy() const { return energy_; }
  uint32_t lastFrameAt() const { return lastFrame_; }
  uint32_t frames() const { return frames_; }    // good frames since begin() (diagnostics)

 private:
  void parseFrame(const uint8_t* p, uint8_t len);
  void feed(uint8_t b);                          // byte-wise frame parser
  void resetParser();
  bool     ok_ = false, present_ = false, moving_ = false;
  uint16_t distCm_ = 0;
  uint8_t  energy_ = 0;
  uint32_t lastFrame_ = 0;
  uint8_t  buf_[48];
  uint8_t  n_ = 0;
  // parser state
  uint8_t  stage_ = 0;                           // 0 header, 1 length, 2 payload, 3 footer
  uint8_t  match_ = 0;                           // matched header / footer bytes
  uint8_t  len_ = 0;                             // payload length of the frame being read
  uint32_t now_ = 0;                             // ms, set by update() for parseFrame()
  uint32_t frames_ = 0;                          // total good frames (diagnostics)
  uint32_t startedAt_ = 0;                       // ms, begin() time
  bool     everOk_ = false, missingLogged_ = false;
};

}  // namespace troll
