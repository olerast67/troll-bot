// Troll Bot — Comms: IComms for the brain plus the comms task on core 0 (~20 Hz): Wi-Fi
// manager, OTA, connectivity edges → EventBus,
// and deferred jobs posted by the web panel.
#include "comms.h"
#include "ota.h"
#include "hal/event_bus.h"

namespace troll {

namespace {
struct Job {
  void (*fn)(void*);
  void* ctx;
};
constexpr uint8_t  JOB_QUEUE_LEN  = 4;
constexpr uint32_t LOOP_PERIOD_MS = 50;    // ~20 Hz; plain vTaskDelay so a blocking job does not
                                           // trigger a catch-up burst afterwards
QueueHandle_t jobs_ = nullptr;
}  // namespace

bool commsPostJob(void (*fn)(void*), void* ctx) {
  if (jobs_ == nullptr || fn == nullptr) return false;
  Job j{fn, ctx};
  if (xQueueSend(jobs_, &j, 0) != pdTRUE) {
    log_w("comms: job queue full");
    return false;
  }
  return true;
}

void Comms::begin(Settings& cfg, WifiManager& wifi) {
  wifi_ = &wifi;
  if (jobs_ == nullptr) {
    jobs_ = xQueueCreate(JOB_QUEUE_LEN, sizeof(Job));
    if (jobs_ == nullptr) log_e("comms: job queue allocation failed");
  }
  otaBegin(cfg.hostname);
}

void Comms::startTask() {
  xTaskCreatePinnedToCore(taskEntry, "comms", TASK_COMMS_STACK, this, TASK_PRIO_COMMS, nullptr, CORE_NETWORK);
}

void Comms::taskEntry(void* self) {
  static_cast<Comms*>(self)->loop();
}

void Comms::loop() {
  for (;;) {
    const uint32_t now = millis();
    wifi_->loop(now);
    otaLoop();

    // Connectivity edges for the brain.
    const bool wifiNow = wifi_->connected();
    if (wifiNow != prevWifi_) {
      prevWifi_ = wifiNow;
      events.post(wifiNow ? Ev::WifiUp : Ev::WifiDown);
    }
    const bool timeNow = wifi_->timeValid();
    if (timeNow && !prevTime_) {
      prevTime_ = true;
      events.post(Ev::TimeSynced);
    }

    runJobs();
    vTaskDelay(pdMS_TO_TICKS(LOOP_PERIOD_MS));
  }
}

void Comms::runJobs() {
  if (jobs_ == nullptr) return;
  Job j;
  while (xQueueReceive(jobs_, &j, 0) == pdTRUE) {
    if (j.fn) j.fn(j.ctx);
  }
}

// ------------------------------------------------------------------ IComms

bool Comms::timeValid() const {
  return wifi_ != nullptr && wifi_->timeValid();
}

uint8_t Comms::localHour() const {
  return wifi_ != nullptr ? wifi_->localHour() : 0;
}

bool Comms::idle() const {
  return !otaInProgress();
}

bool Comms::wifiUp() const {
  return wifi_ != nullptr && wifi_->connected();
}

}  // namespace troll
