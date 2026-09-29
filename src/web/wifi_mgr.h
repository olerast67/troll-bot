#pragma once
// Troll Bot — Wi-Fi: station with the saved credentials, access point "TROLL-xxxx" as a
// fallback / for first setup, mDNS <hostname>.local, NTP for quiet hours.
// The access point password is devicePassword() from settings_store.h.
#include <Arduino.h>
#include "config.h"
#include "core/types.h"

namespace troll {

class WifiManager {
 public:
  void begin(Settings& cfg);
  void loop(uint32_t now);                    // comms task: reconnects, AP fallback, NTP
  bool connected() const;
  bool apMode() const { return ap_; }
  String ip() const;
  String apSsid() const { return apSsid_; }
  // Apply new credentials right away (from the panel). Empty ssid → AP only.
  void reconnect(const char* ssid, const char* pass);
  // Owner action (long press of the button): bring the access point up next to the station,
  // e.g. after the router was replaced. Any task. It goes down again by itself once the
  // station is connected and nobody has used the access point for two minutes.
  void requestAp();
  bool timeValid() const { return timeValid_; }
  uint8_t localHour() const;                  // uses cfg.tzOffsetHours

 private:
  void startAp();
  void startSta();
  void stopAp();
  void startMdns();
  void onStaConnected(uint32_t now);
  void onStaDropped(uint32_t now);
  bool hasCredentials() const;
  Settings* cfg_ = nullptr;
  bool      ap_ = false, timeValid_ = false, staStarted_ = false;
  uint32_t  staSince_ = 0, lastRetry_ = 0;
  String    apSsid_;
  // --- private state (comms task unless noted)
  volatile bool up_ = false;             // cached WiFi.status() == WL_CONNECTED, read by any task
  bool      wasUp_ = false, everUp_ = false, mdns_ = false;
  uint32_t  downSince_ = 0, upSince_ = 0, lastTimeCheck_ = 0;
  uint32_t  apSince_ = 0;
  volatile bool apRequested_ = false;    // set by any task, consumed by loop()
};

}  // namespace troll
