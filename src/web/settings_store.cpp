// Troll Bot — NVS persistence: the Settings blob (namespace "cfg") and the brain's
// key/value store (namespace "brain", IStore).
#include "settings_store.h"

namespace troll {

namespace {
constexpr uint8_t     SETTINGS_VERSION = 1;
constexpr const char* CFG_NAMESPACE    = "cfg";
constexpr const char* CFG_KEY          = "blob";
constexpr const char* BRAIN_NAMESPACE  = "brain";
constexpr size_t      BLOB_SIZE        = 1 + sizeof(Settings);   // version byte + struct

// Make sure every string in a freshly loaded struct is terminated, whatever the flash held.
void terminateStrings(Settings& s) {
  s.hostname[sizeof(s.hostname) - 1] = 0;
  s.wifiSsid[sizeof(s.wifiSsid) - 1] = 0;
  s.wifiPass[sizeof(s.wifiPass) - 1] = 0;
  s.tgToken[sizeof(s.tgToken) - 1]   = 0;
  s.tgChatId[sizeof(s.tgChatId) - 1] = 0;
}
}  // namespace

// ------------------------------------------------------------------ NvsStore ("brain")

bool NvsStore::begin() {
  if (open_) return true;
  open_ = prefs_.begin(BRAIN_NAMESPACE, false);
  if (!open_) log_e("nvs: cannot open namespace '%s'", BRAIN_NAMESPACE);
  return open_;
}

float NvsStore::getF(const char* key, float def) {
  if (!open_ || key == nullptr) return def;
  return prefs_.getFloat(key, def);
}

void NvsStore::putF(const char* key, float v) {
  if (!open_ || key == nullptr) return;
  if (prefs_.putFloat(key, v) == 0) log_w("nvs: putFloat '%s' failed", key);
}

int32_t NvsStore::getI(const char* key, int32_t def) {
  if (!open_ || key == nullptr) return def;
  return prefs_.getInt(key, def);
}

void NvsStore::putI(const char* key, int32_t v) {
  if (!open_ || key == nullptr) return;
  if (prefs_.putInt(key, v) == 0) log_w("nvs: putInt '%s' failed", key);
}

void NvsStore::clear() {
  if (!open_) return;
  if (prefs_.clear()) log_i("nvs: learning and mood cleared");
  else                log_w("nvs: clear failed");
}

// ------------------------------------------------------------------ Settings blob ("cfg")

bool loadSettings(Settings& s) {
  Preferences p;
  if (!p.begin(CFG_NAMESPACE, true)) {
    // First boot: the namespace does not exist yet. Defaults stay.
    log_i("settings: no saved settings, using defaults");
    return false;
  }
  const size_t stored = p.getBytesLength(CFG_KEY);
  if (stored != BLOB_SIZE) {
    if (stored != 0) log_w("settings: blob size %u, expected %u — keeping defaults", (unsigned)stored, (unsigned)BLOB_SIZE);
    else             log_i("settings: no saved settings, using defaults");
    p.end();
    return false;
  }
  uint8_t buf[BLOB_SIZE];
  const size_t got = p.getBytes(CFG_KEY, buf, sizeof(buf));
  p.end();
  if (got != BLOB_SIZE) {
    log_w("settings: short read (%u) — keeping defaults", (unsigned)got);
    return false;
  }
  if (buf[0] != SETTINGS_VERSION) {
    log_w("settings: version %u, firmware expects %u — keeping defaults", buf[0], SETTINGS_VERSION);
    return false;
  }
  memcpy(&s, buf + 1, sizeof(Settings));
  terminateStrings(s);
  log_i("settings: loaded (toxicity %u, host '%s', wifi '%s')", s.toxicity, s.hostname, s.wifiSsid);
  return true;
}

bool saveSettings(const Settings& s) {
  Preferences p;
  if (!p.begin(CFG_NAMESPACE, false)) {
    log_e("settings: cannot open namespace '%s'", CFG_NAMESPACE);
    return false;
  }
  uint8_t buf[BLOB_SIZE];
  buf[0] = SETTINGS_VERSION;
  memcpy(buf + 1, &s, sizeof(Settings));
  const size_t written = p.putBytes(CFG_KEY, buf, sizeof(buf));
  p.end();
  if (written != BLOB_SIZE) {
    log_e("settings: write failed (%u of %u bytes)", (unsigned)written, (unsigned)BLOB_SIZE);
    return false;
  }
  log_i("settings: saved");
  return true;
}

void resetSettings() {
  Preferences p;
  if (!p.begin(CFG_NAMESPACE, false)) return;
  p.clear();
  p.end();
  log_i("settings: reset to defaults (takes effect after reboot)");
}

}  // namespace troll
