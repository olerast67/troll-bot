// Troll Bot — FreeRTOS plumbing between tasks: sensor events, web commands, telemetry.
#include "event_bus.h"
#include "config.h"

namespace troll {

EventBus       events;
CommandBus     commands;
TelemetryShare telemetryShare;

namespace {
constexpr uint32_t DROP_LOG_INTERVAL_MS = 1000;
}

// ------------------------------------------------------------------ EventBus

void EventBus::begin() {
  if (q_ != nullptr) return;
  q_ = xQueueCreate(EVENT_QUEUE_LEN, sizeof(Event));
  if (q_ == nullptr) log_e("event queue: allocation failed");
}

bool EventBus::post(Ev type, int32_t arg) {
  if (q_ == nullptr) return false;
  Event e;
  e.type = type;
  e.arg  = arg;
  e.t    = millis();
  if (xQueueSend(q_, &e, 0) == pdTRUE) return true;

  // Queue full: the brain is stalled or flooded. Drop, but say so at most once a second.
  static uint32_t lastWarn = 0;
  static uint32_t dropped  = 0;
  dropped++;
  const uint32_t now = millis();
  if (lastWarn == 0 || now - lastWarn >= DROP_LOG_INTERVAL_MS) {
    lastWarn = now;
    log_w("event queue full: dropped ev %u (%u dropped so far)", (unsigned)type, (unsigned)dropped);
  }
  return false;
}

bool EventBus::postFromISR(Ev type, int32_t arg) {
  if (q_ == nullptr) return false;
  Event e;
  e.type = type;
  e.arg  = arg;
  e.t    = (uint32_t)(xTaskGetTickCountFromISR() * portTICK_PERIOD_MS);
  BaseType_t woken = pdFALSE;
  const bool ok = xQueueSendFromISR(q_, &e, &woken) == pdTRUE;
  if (woken == pdTRUE) portYIELD_FROM_ISR();
  return ok;
}

bool EventBus::receive(Event& out, uint32_t waitMs) {
  if (q_ == nullptr) return false;
  return xQueueReceive(q_, &out, pdMS_TO_TICKS(waitMs)) == pdTRUE;
}

// ------------------------------------------------------------------ CommandBus

void CommandBus::begin() {
  if (q_ != nullptr) return;
  q_ = xQueueCreate(COMMAND_QUEUE_LEN, sizeof(Command));
  if (q_ == nullptr) log_e("command queue: allocation failed");
}

bool CommandBus::post(const Command& c) {
  if (q_ == nullptr) return false;
  // Web callbacks may wait a little: a command is worth more than an event.
  if (xQueueSend(q_, &c, pdMS_TO_TICKS(20)) == pdTRUE) return true;
  static uint32_t lastWarn = 0;
  const uint32_t now = millis();
  if (lastWarn == 0 || now - lastWarn >= DROP_LOG_INTERVAL_MS) {
    lastWarn = now;
    log_w("command queue full: dropped cmd %u", (unsigned)c.id);
  }
  return false;
}

bool CommandBus::receive(Command& out) {
  if (q_ == nullptr) return false;
  return xQueueReceive(q_, &out, 0) == pdTRUE;
}

// ------------------------------------------------------------------ TelemetryShare

void TelemetryShare::begin() {
  if (mtx_ != nullptr) return;
  mtx_ = xSemaphoreCreateMutex();
  if (mtx_ == nullptr) log_e("telemetry mutex: allocation failed");
}

void TelemetryShare::publish(const Telemetry& t) {
  if (mtx_ == nullptr) { t_ = t; return; }
  if (xSemaphoreTake(mtx_, pdMS_TO_TICKS(50)) != pdTRUE) return;   // a reader is slow; skip this one
  t_ = t;
  xSemaphoreGive(mtx_);
}

void TelemetryShare::read(Telemetry& out) {
  if (mtx_ == nullptr) { out = t_; return; }
  xSemaphoreTake(mtx_, portMAX_DELAY);
  out = t_;
  xSemaphoreGive(mtx_);
}

}  // namespace troll
