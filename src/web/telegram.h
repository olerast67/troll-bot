#pragma once
// Troll Bot — passive-aggressive Telegram messages. Raw HTTPS POST to api.telegram.org
// sendMessage; no library. Sending blocks 1–3 s, so it only runs on the comms task.
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include "config.h"
#include "core/types.h"

namespace troll {

class Telegram {
 public:
  void begin(Settings& cfg);
  bool enqueue(const char* utf8);       // any task; false if disabled / not configured / full
  void loop();                          // comms task: sends what is queued
  bool sendNow(const char* utf8);       // blocking; also used by "test message" in the panel
  bool configured() const;
  // Something is being sent, or is queued and could be sent now (network up). Any task.
  bool busy() const;
  uint32_t sent() const { return sent_; }
  uint32_t failed() const { return failed_; }

 private:
  struct Msg { char text[160]; };
  Settings*     cfg_ = nullptr;
  QueueHandle_t q_ = nullptr;
  uint32_t      sent_ = 0, failed_ = 0, lastSendAt_ = 0;
  volatile bool sending_ = false;
};

}  // namespace troll
