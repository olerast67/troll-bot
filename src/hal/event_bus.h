#pragma once
// Troll Bot — FreeRTOS plumbing between tasks: sensor events, web commands, telemetry.
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include "core/types.h"

namespace troll {

// Sensor task → brain task. Dropped (with a log) when the queue is full.
class EventBus {
 public:
  void begin();
  bool post(Ev type, int32_t arg = 0);
  bool postFromISR(Ev type, int32_t arg = 0);
  bool receive(Event& out, uint32_t waitMs = 0);
 private:
  QueueHandle_t q_ = nullptr;
};

// Web panel / serial console → brain task.
class CommandBus {
 public:
  void begin();
  bool post(const Command& c);
  bool receive(Command& out);
 private:
  QueueHandle_t q_ = nullptr;
};

// Brain → web panel. Published twice a second by the brain task.
class TelemetryShare {
 public:
  void begin();
  void publish(const Telemetry& t);
  void read(Telemetry& out);
 private:
  Telemetry t_;
  SemaphoreHandle_t mtx_ = nullptr;
};

extern EventBus       events;
extern CommandBus     commands;
extern TelemetryShare telemetryShare;

}  // namespace troll
