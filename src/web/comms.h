#pragma once
// Troll Bot — Comms: implements IComms for the brain and owns the comms task on core 0
// (Wi-Fi manager loop, OTA loop, connectivity events).
#include <Arduino.h>
#include "config.h"
#include "core/types.h"
#include "core/robot_api.h"
#include "wifi_mgr.h"

namespace troll {

class Comms : public IComms {
 public:
  void begin(Settings& cfg, WifiManager& wifi);
  void startTask();

  // IComms
  bool timeValid() const override;
  uint8_t localHour() const override;
  bool wifiUp() const override;
  int32_t secondsToNewYear() const override;   // -1 until NTP has set the clock

  // No firmware update is being written. main.cpp waits for this before deep sleep. Any task.
  bool idle() const;

 private:
  static void taskEntry(void* self);
  void loop();
  void runJobs();
  WifiManager* wifi_ = nullptr;
  const Settings* cfg_ = nullptr;
  bool prevWifi_ = false, prevTime_ = false;
};

// Module-internal (web/): work that must not run on the async_tcp task — blocking sensor
// calibration. The panel posts a job, the comms task runs it on its next
// loop. Returns false when the queue is full or comms has not begun.
bool commsPostJob(void (*fn)(void* ctx), void* ctx);

}  // namespace troll
