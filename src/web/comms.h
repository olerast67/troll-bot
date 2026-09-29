#pragma once
// Troll Bot — Comms: implements IComms for the brain and owns the comms task on core 0
// (Wi-Fi manager loop, OTA loop, Telegram queue, connectivity events).
#include <Arduino.h>
#include "config.h"
#include "core/types.h"
#include "core/robot_api.h"
#include "wifi_mgr.h"
#include "telegram.h"
#include "ble_hid.h"

namespace troll {

class Comms : public IComms {
 public:
  void begin(Settings& cfg, WifiManager& wifi, Telegram& tg, BleHid& hid);
  void startTask();

  // IComms
  bool telegram(const char* utf8) override;
  bool hidReady() const override;
  void hid(HidAction a) override;
  bool timeValid() const override;
  uint8_t localHour() const override;
  bool wifiUp() const override;

  // Nothing is on its way out (Telegram). main.cpp waits for this before deep sleep. Any task.
  bool idle() const;

 private:
  static void taskEntry(void* self);
  void loop();
  void runJobs();
  Settings*    cfg_ = nullptr;
  WifiManager* wifi_ = nullptr;
  Telegram*    tg_ = nullptr;
  BleHid*      hid_ = nullptr;
  bool prevWifi_ = false, prevHid_ = false, prevTime_ = false;
  bool prevPairing_ = false;
};

// Module-internal (web/): work that must not run on the async_tcp task — blocking sensor
// calibration, a Telegram test send. The panel posts a job, the comms task runs it on its next
// loop. Returns false when the queue is full or comms has not begun.
bool commsPostJob(void (*fn)(void* ctx), void* ctx);

}  // namespace troll
