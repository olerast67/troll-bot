// Troll Bot — Comms: IComms for the brain plus the comms task on core 0 (~20 Hz): Wi-Fi
// manager, OTA, Telegram queue, BLE pairing-window housekeeping, connectivity edges → EventBus,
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

void Comms::begin(Settings& cfg, WifiManager& wifi, Telegram& tg, BleHid& hid) {
  cfg_  = &cfg;
  wifi_ = &wifi;
  tg_   = &tg;
  hid_  = &hid;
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
    tg_->loop();

    // Connectivity edges for the brain.
    const bool wifiNow = wifi_->connected();
    if (wifiNow != prevWifi_) {
      prevWifi_ = wifiNow;
      events.post(wifiNow ? Ev::WifiUp : Ev::WifiDown);
    }
    const bool hidNow = hid_->connected();
    if (hidNow != prevHid_) {
      prevHid_ = hidNow;
      events.post(hidNow ? Ev::HidConnected : Ev::HidDisconnected);
    }
    const bool timeNow = wifi_->timeValid();
    if (timeNow && !prevTime_) {
      prevTime_ = true;
      events.post(Ev::TimeSynced);
    }

    // BLE pairing window ran out: re-evaluate advertising (stops it when nobody bonded).
    const bool pairingNow = hid_->pairingOpen();
    if (prevPairing_ && !pairingNow) {
      log_i("comms: BLE pairing window closed");
      hid_->setEnabled(hid_->enabled());
    }
    prevPairing_ = pairingNow;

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

bool Comms::telegram(const char* utf8) {
  if (cfg_ == nullptr || !cfg_->telegramEnabled || tg_ == nullptr) return false;
  return tg_->enqueue(utf8);
}

bool Comms::hidReady() const {
  return cfg_ != nullptr && cfg_->hidEnabled && hid_ != nullptr && hid_->connected();
}

void Comms::hid(HidAction a) {
  if (!hidReady()) return;
  hid_->action(a);
}

bool Comms::timeValid() const {
  return wifi_ != nullptr && wifi_->timeValid();
}

uint8_t Comms::localHour() const {
  return wifi_ != nullptr ? wifi_->localHour() : 0;
}

bool Comms::idle() const {
  return tg_ == nullptr || !tg_->busy();
}

bool Comms::wifiUp() const {
  return wifi_ != nullptr && wifi_->connected();
}

}  // namespace troll
