// Troll Bot — Wi-Fi manager: station with the saved credentials, "TROLL-xxxx" access point as
// the fallback / first-setup network, mDNS <hostname>.local and NTP for the quiet hours.
//
// Runs on the comms task (loop) except reconnect(), which the panel calls from the async_tcp
// task, requestAp() and the const getters, which any task may call.
//
// The access point is protected with devicePassword(), never with a constant. It comes up by
// itself only when there are no credentials or the station has not connected since boot (or
// since new credentials were entered); a link that drops after it worked is only retried, so
// a router reboot does not open a second way in. requestAp() is the owner's manual override.
//
// One radio serves both roles: while the access point is up the core's auto-reconnect is off
// and the station is retried from loop() only when nobody is connected to the access point,
// otherwise the back-to-back scans would keep knocking the owner's phone off it.
#include "wifi_mgr.h"
#include <WiFi.h>
#include "settings_store.h"
#include <ESPmDNS.h>
#include <esp_mac.h>
#include <time.h>

namespace troll {

namespace {
constexpr uint32_t STA_RETRY_MS       = 30000;   // re-issue WiFi.begin while the station is down
constexpr uint32_t AP_AFTER_BOOT_MS   = 30000;   // never connected since boot → start the AP
constexpr uint32_t AP_LINGER_MS       = 120000;  // STA up and nobody on the AP → stop the AP
constexpr uint32_t TIME_CHECK_MS      = 1000;
constexpr time_t   TIME_VALID_AFTER   = 1700000000;   // 2023-11-14: anything later is a real clock
constexpr uint16_t OTA_PORT           = 3232;
constexpr const char* NTP_1           = "pool.ntp.org";
constexpr const char* NTP_2           = "time.google.com";
}  // namespace

bool WifiManager::hasCredentials() const {
  return cfg_ != nullptr && cfg_->wifiSsid[0] != 0;
}

void WifiManager::begin(Settings& cfg) {
  cfg_ = &cfg;

  // AP name from the station MAC — stable per board, readable in a phone's Wi-Fi list.
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char tail[8];
  snprintf(tail, sizeof(tail), "%02X%02X", mac[4], mac[5]);
  apSsid_ = String(AP_SSID_PREFIX) + tail;

  WiFi.persistent(false);       // credentials live in our own Settings blob, not in the Wi-Fi NVS
  WiFi.setAutoReconnect(true);
  WiFi.setHostname(cfg_->hostname);

  if (hasCredentials()) {
    WiFi.mode(WIFI_STA);
    devicePassword();   // generated on the very first boot, with the radio on for the RNG
    startSta();
  } else {
    log_i("wifi: no credentials, access point only");
    WiFi.mode(WIFI_AP);
    startAp();
  }
}

void WifiManager::startSta() {
  if (!hasCredentials()) return;
  const uint32_t now = millis();
  WiFi.begin(cfg_->wifiSsid, cfg_->wifiPass);
  staStarted_ = true;
  staSince_   = now;
  lastRetry_  = now;
  downSince_  = now;
  log_i("wifi: connecting to '%s'", cfg_->wifiSsid);
}

void WifiManager::startAp() {
  if (ap_) return;
  WiFi.mode(staStarted_ ? WIFI_AP_STA : WIFI_AP);
  if (!WiFi.softAP(apSsid_.c_str(), devicePassword())) {
    log_e("wifi: softAP start failed");
    return;
  }
  ap_ = true;
  apSince_ = millis();
  WiFi.setAutoReconnect(false);   // loop() paces the station retries while the AP is up
  log_i("wifi: access point '%s' up, %s", apSsid_.c_str(), WiFi.softAPIP().toString().c_str());
  startMdns();
}

void WifiManager::stopAp() {
  if (!ap_) return;
  WiFi.softAPdisconnect(false);
  WiFi.mode(WIFI_STA);
  ap_ = false;
  WiFi.setAutoReconnect(true);
  log_i("wifi: access point stopped, station is up");
}

void WifiManager::startMdns() {
  if (mdns_ || cfg_ == nullptr) return;
  if (!MDNS.begin(cfg_->hostname)) {
    log_w("wifi: mDNS start failed");
    return;
  }
  MDNS.addService("http", "tcp", 80);
  MDNS.enableArduino(OTA_PORT, false);   // lets `pio run -t upload` find the robot by name
  mdns_ = true;
  log_i("wifi: mDNS http://%s.local", cfg_->hostname);
}

void WifiManager::onStaConnected(uint32_t now) {
  everUp_ = true;
  upSince_ = now;
  log_i("wifi: connected to '%s', ip %s, rssi %d", WiFi.SSID().c_str(),
        WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
  configTime(0, 0, NTP_1, NTP_2);   // UTC; tzOffsetHours is applied in localHour()
  startMdns();
}

void WifiManager::onStaDropped(uint32_t now) {
  downSince_ = now;
  lastRetry_ = now;
  log_w("wifi: station link lost");
}

void WifiManager::loop(uint32_t now) {
  const bool up = WiFi.status() == WL_CONNECTED;
  up_ = up;

  if (up && !wasUp_)  onStaConnected(now);
  if (!up && wasUp_)  onStaDropped(now);
  wasUp_ = up;

  if (apRequested_) {
    apRequested_ = false;
    if (!ap_) {
      log_i("wifi: access point requested by the owner");
      startAp();
    }
  }

  if (!up && staStarted_) {
    if (elapsed(now, lastRetry_) >= STA_RETRY_MS) {
      lastRetry_ = now;
      if (ap_ && WiFi.softAPgetStationNum() > 0) {
        // Somebody is on the access point (most likely typing the new credentials): a scan
        // would take the radio off the AP channel and drop them.
        log_d("wifi: access point in use, station retry skipped");
      } else {
        log_i("wifi: retrying '%s'", cfg_->wifiSsid);
        WiFi.disconnect(false, false, 50);
        WiFi.begin(cfg_->wifiSsid, cfg_->wifiPass);
      }
    }
    // Automatic fallback only while the station has never worked since boot / since the
    // credentials changed. A link that drops later is retried, the AP stays closed.
    if (!ap_ && !everUp_ && elapsed(now, staSince_) >= AP_AFTER_BOOT_MS) {
      log_w("wifi: no connection after %u s, starting the access point", (unsigned)(elapsed(now, staSince_) / 1000));
      startAp();
    }
  }

  // The station is up: keep the AP a while for whoever is on it, then switch it off.
  if (up && ap_ && staStarted_ && elapsed(now, upSince_) >= AP_LINGER_MS && elapsed(now, apSince_) >= AP_LINGER_MS &&
      WiFi.softAPgetStationNum() == 0) {
    stopAp();
  }

  if (up && !timeValid_ && elapsed(now, lastTimeCheck_) >= TIME_CHECK_MS) {
    lastTimeCheck_ = now;
    const time_t t = time(nullptr);
    if (t > TIME_VALID_AFTER) {
      timeValid_ = true;
      struct tm tm;
      const time_t local = t + (time_t)cfg_->tzOffsetHours * 3600;
      gmtime_r(&local, &tm);
      log_i("wifi: time synced, local %02d:%02d", tm.tm_hour, tm.tm_min);
    }
  }
}

bool WifiManager::connected() const {
  return up_;
}

void WifiManager::requestAp() {
  apRequested_ = true;   // picked up by loop() on the comms task
}

String WifiManager::ip() const {
  if (up_) return WiFi.localIP().toString();
  if (ap_) return WiFi.softAPIP().toString();
  return String();
}

void WifiManager::reconnect(const char* ssid, const char* pass) {
  if (cfg_ == nullptr) return;
  if (ssid != cfg_->wifiSsid) {
    strncpy(cfg_->wifiSsid, ssid ? ssid : "", sizeof(cfg_->wifiSsid) - 1);
    cfg_->wifiSsid[sizeof(cfg_->wifiSsid) - 1] = 0;
  }
  if (pass != cfg_->wifiPass) {
    strncpy(cfg_->wifiPass, pass ? pass : "", sizeof(cfg_->wifiPass) - 1);
    cfg_->wifiPass[sizeof(cfg_->wifiPass) - 1] = 0;
  }

  WiFi.setHostname(cfg_->hostname);
  if (!hasCredentials()) {
    log_i("wifi: credentials cleared, access point only");
    WiFi.disconnect(false, false, 50);
    staStarted_ = false;
    everUp_ = false;
    up_ = false;
    wasUp_ = false;
    startAp();
    return;
  }
  WiFi.mode(ap_ ? WIFI_AP_STA : WIFI_STA);
  WiFi.disconnect(false, false, 50);
  everUp_ = false;    // a fresh attempt: the AP fallback uses the boot timing again
  wasUp_  = false;
  up_     = false;
  startSta();
}

uint8_t WifiManager::localHour() const {
  const time_t t = time(nullptr) + (time_t)(cfg_ ? cfg_->tzOffsetHours : 0) * 3600;
  struct tm tm;
  gmtime_r(&t, &tm);
  return (uint8_t)tm.tm_hour;
}

}  // namespace troll
