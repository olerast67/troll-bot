#pragma once
// Troll Bot — tagged diagnostic lines for the USB serial log.
//
// Every line starts with a fixed tag ("[BRAIN] ", "[EV] ", "[MAN] ", "[SENS] ", "[SELFTEST] ",
// "[BOOT] ", ...) so that a person or a program reading the log can grep for it. Producers
// never touch Serial: they put a finished line into a ring buffer and return at once; the
// console task (hal/console.cpp) is the only one that writes the buffer out. A line that
// does not fit is dropped and counted, nobody ever waits for the USB host.
//
// This is the one exception to "log_i / log_w / log_e only": those stay for free-form
// messages, Diag carries the machine-readable ones.
#include <Arduino.h>
#include <stdarg.h>
#include "config.h"

namespace troll {

class Diag {
 public:
  static constexpr size_t kShortLine = 160;    // printf(): brain, motion, boot
  static constexpr size_t kLongLine  = 512;    // printfLong(): [SENS], [SELFTEST], [STATUS]

  void begin();

  // One line without the newline. Any task, never from an ISR. Returns false when dropped.
  bool line(const char* text);
  // Formats on the caller's stack: kShortLine bytes. For the realtime tasks.
  bool printf(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
  // Formats into a kLongLine buffer on the caller's stack and, when the ring is full, waits
  // up to waitMs for room. Only for tasks that may block (console, self-test, setup).
  bool printfLong(uint32_t waitMs, const char* fmt, ...) __attribute__((format(printf, 3, 4)));

  // "[EV] ..." lines are noisy: off by default, switched by the console (`events on|off`).
  void setEvents(bool on) { events_ = on; }
  bool events() const { return events_; }

  // Console task: moves up to `cap` queued bytes into `out`, returns how many.
  size_t drain(char* out, size_t cap);
  uint32_t dropped() const { return dropped_; }

  // IRobot::log for the brain. Drops "[EV]" lines while events are switched off.
  static void brainSink(const char* line);

 private:
  bool put(const char* text, size_t len);

  char*    buf_ = nullptr;
  size_t   cap_ = 0, head_ = 0, count_ = 0;
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  volatile bool     events_ = false;
  volatile uint32_t dropped_ = 0;
};

extern Diag diag;

}  // namespace troll
